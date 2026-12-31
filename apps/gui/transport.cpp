#include "transport.h"
#include "blocks.h"
#include "transport_parts.h"

#include "application.h"
#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "audio/spectrum.h"
#include "core/parallel.h"
#include "icons/icons.h"

#include <QButtonGroup>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QResizeEvent>
#include <QSettings>
#include <QShortcut>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <functional>
#include <memory>
#include <span>

namespace wq::gui {
namespace {

const QString kFollowKey = QStringLiteral("transport/playOnSelect");
const QString kVisualModeKey = QStringLiteral("transport/visualMode");
constexpr int kWaveBuckets = 200;
constexpr int kMeterMs = 40;

constexpr std::size_t kWaveParts = 8;  // of a mix, made at once on several cores

using SoundMaker = std::function<std::unique_ptr<wq::audio::SoundSource>()>;

VisualMode load_visual_mode() {
    const QString value = settings().value(kVisualModeKey).toString();
    if (value == QLatin1StringView("spectrum")) {
        return VisualMode::Spectrum;
    }
    if (value == QLatin1StringView("envelope")) {
        return VisualMode::Envelope;
    }
    return VisualMode::Wave;
}

void save_visual_mode(VisualMode mode) {
    const QString value = mode == VisualMode::Spectrum   ? QStringLiteral("spectrum")
                          : mode == VisualMode::Envelope ? QStringLiteral("envelope")
                                                         : QStringLiteral("wave");
    settings().setValue(kVisualModeKey, value);
}

struct PartAnalysis {
    std::array<float, wq::audio::kSpectrumBands> spectrum_sum{};
    int fft_count = 0;
};

// Analyzes buckets [first, end) of the sound: left/right peak amplitude and
// averaged FFT spectrum windows.
void analyze_part(wq::audio::SoundSource& sound, std::size_t first, std::size_t end, std::vector<float>& peaks_left,
                  std::vector<float>& peaks_right, std::size_t max_windows, PartAnalysis& part, std::stop_token stop) {
    const auto& format = sound.format();
    if (format.channels <= 0) {
        return;
    }
    const auto total = std::max<std::int64_t>(format.samples, 1);
    const auto buckets = static_cast<std::int64_t>(peaks_left.size());
    const auto frame_of = [&](std::size_t bucket) {
        return (static_cast<std::int64_t>(bucket) * total + buckets - 1) / buckets;
    };
    const std::int64_t start_frame = frame_of(first);
    std::int64_t frame = start_frame;
    const std::int64_t last = frame_of(end);
    const std::int64_t span = std::max<std::int64_t>(last - start_frame, 1);
    if (frame > 0) {
        sound.seek(frame);
    }

    const auto channels = static_cast<std::size_t>(format.channels);
    const float inv_channels = channels > 0 ? 1.0f / static_cast<float>(channels) : 1.0f;
    std::vector<float> buffer(4096 * channels);

    const std::size_t fft_size = wq::audio::kSpectrumFftSize;
    std::array<float, wq::audio::kSpectrumFftSize> fft_buf{};
    std::size_t fft_fill = 0;
    const auto window_target = static_cast<std::size_t>(std::max<std::size_t>(
        1,
        std::min<std::size_t>(max_windows, static_cast<std::size_t>(span / static_cast<std::int64_t>(fft_size)) + 1)));
    const std::int64_t window_step = std::max<std::int64_t>(1, span / static_cast<std::int64_t>(window_target));
    std::int64_t next_window = start_frame;
    bool capturing = false;

    const auto flush_fft = [&] {
        if (fft_fill == 0) {
            return;
        }
        const auto bands =
            wq::audio::compute_spectrum(std::span<const float>(fft_buf).first(fft_fill), format.sample_rate);
        for (std::size_t b = 0; b < wq::audio::kSpectrumBands; ++b) {
            part.spectrum_sum[b] += bands[b];
        }
        ++part.fft_count;
        fft_fill = 0;
        capturing = false;
    };

    while (frame < last && !stop.stop_requested()) {
        const auto want = static_cast<std::size_t>(std::min<std::int64_t>(4096, last - frame));
        const auto frames = sound.read(std::span(buffer).first(want * channels));
        if (frames == 0) {
            break;
        }
        for (std::size_t i = 0; i < frames; ++i, ++frame) {
            const auto bucket = static_cast<std::size_t>(std::clamp<std::int64_t>(
                frame * buckets / total, static_cast<std::int64_t>(first), static_cast<std::int64_t>(end) - 1));
            float& peak_l = peaks_left[bucket];
            float& peak_r = peaks_right[bucket];
            float mono = 0.0f;
            for (std::size_t c = 0; c < channels; ++c) {
                const float sample = buffer[i * channels + c];
                const float abs_sample = std::abs(sample);
                if (channels == 1 || c % 2 == 0) {
                    peak_l = std::max(peak_l, abs_sample);
                } else {
                    peak_r = std::max(peak_r, abs_sample);
                }
                mono += sample;
            }
            if (channels == 1) {
                peak_r = peak_l;
            }
            mono *= inv_channels;

            if (!capturing && static_cast<std::size_t>(part.fft_count) < window_target && frame >= next_window) {
                capturing = true;
                fft_fill = 0;
                next_window += window_step;
            }
            if (capturing) {
                fft_buf[fft_fill++] = mono;
                if (fft_fill == fft_size) {
                    flush_fft();
                }
            }
        }
    }

    if (!stop.stop_requested() && capturing && fft_fill > 0) {
        flush_fft();
    }
}

// Computes stereo L/R peaks, smoothed peak-contour envelope, and averaged
// spectrum on a worker thread; a sound that can't be made returns empty data.
WaveData analyze_wave(const SoundMaker& make, bool in_parts, std::stop_token stop) {
    WaveData result;
    std::vector<float> peaks_left(kWaveBuckets, 0.0f);
    std::vector<float> peaks_right(kWaveBuckets, 0.0f);
    try {
        const std::size_t parts = in_parts ? kWaveParts : 1;
        const std::size_t max_windows = parts == 1 ? 32 : 8;
        std::vector<std::unique_ptr<wq::audio::SoundSource>> sounds;
        for (std::size_t part = 0; part < parts; ++part) {
            if (stop.stop_requested()) {
                return {};
            }
            auto sound = make();  // the first one decodes what a mix needs
            if (!sound) {
                return {};
            }
            sounds.push_back(std::move(sound));
        }
        result.stereo = sounds.front()->format().channels > 1;
        std::vector<PartAnalysis> part_results(parts);
        wq::parallel_for(
            parts,
            [&](std::size_t part) {
                analyze_part(*sounds[part], part * kWaveBuckets / parts, (part + 1) * kWaveBuckets / parts, peaks_left,
                             peaks_right, max_windows, part_results[part], stop);
            },
            stop);
        if (stop.stop_requested()) {
            return {};
        }

        std::vector<float> combined(kWaveBuckets, 0.0f);
        for (std::size_t b = 0; b < kWaveBuckets; ++b) {
            combined[b] = std::max(peaks_left[b], peaks_right[b]);
        }
        result.peaks_left = std::move(peaks_left);
        result.peaks_right = std::move(peaks_right);
        result.envelope = wq::audio::smooth_envelope(wq::audio::smooth_envelope(combined));

        std::array<float, wq::audio::kSpectrumBands> spectrum_sum{};
        int total_ffts = 0;
        for (const auto& part : part_results) {
            total_ffts += part.fft_count;
            for (std::size_t b = 0; b < wq::audio::kSpectrumBands; ++b) {
                spectrum_sum[b] += part.spectrum_sum[b];
            }
        }
        if (total_ffts > 0) {
            const float inv_count = 1.0f / static_cast<float>(total_ffts);
            result.spectrum.resize(wq::audio::kSpectrumBands);
            for (std::size_t b = 0; b < wq::audio::kSpectrumBands; ++b) {
                result.spectrum[b] = spectrum_sum[b] * inv_count;
            }
        }
    } catch (const std::exception&) {
        return {};
    }
    if (stop.stop_requested()) {
        return {};
    }
    return result;
}

}  // namespace

bool play_on_select() {
    return settings().value(kFollowKey, false).toBool();
}

void set_play_on_select(bool on) {
    settings().setValue(kFollowKey, on);
}

VisualMode visual_mode() {
    return load_visual_mode();
}

void set_visual_mode(VisualMode mode) {
    save_visual_mode(mode);
    settings().sync();
}

Transport::Transport(Session& session, Playback& playback, QWidget* parent)
    : QWidget(parent), session_(session), playback_(playback), decode_hub_(std::make_shared<DecodeHub>(&session)) {
    connect(&session_, &QObject::destroyed, this, [hub = decode_hub_] {
        const std::lock_guard lock(hub->mutex);
        hub->session = nullptr;
        hub->stop.request_stop();
        hub->batch_stop.request_stop();
    });
    title_ = new ElidedLabel(this);
    title_->setFont(scaled_font(font(), 1.0, true));
    title_->set_full_text(tx(Text::CommonNothingSelected));
    subtitle_ = new ElidedLabel(this);
    subtitle_->set_full_text(tx(Text::TransportSelectASoundOrWemSpace));
    subtitle_->setObjectName(QStringLiteral("muted"));
    subtitle_->setFont(scaled_font(font(), 0.9));
    sounds_icon_ = new QLabel(this);
    sounds_count_ = new QLabel(this);
    actions_icon_ = new QLabel(this);
    actions_count_ = new QLabel(this);
    for (auto* label : {sounds_count_, actions_count_}) {
        label->setObjectName(QStringLiteral("muted"));
        label->setFont(scaled_font(font(), 0.9));
    }
    update_summary();

    wave_ = new Waveform(this);
    wave_->setMinimumHeight(52);
    wave_->set_mode(load_visual_mode());
    connect(wave_, &Waveform::mode_changed, this, [](VisualMode mode) { wq::gui::set_visual_mode(mode); });
    time_ = new QLabel(this);
    time_->setObjectName(QStringLiteral("muted"));
    time_->setFont(mono_font());
    time_->setAlignment(Qt::AlignRight);

    const auto tool = [this](const QString& icon, const QString& tip, int size) {
        auto* button = new QToolButton(this);
        button->setIcon(icons::get(icon));
        button->setToolTip(tip);
        button->setIconSize(QSize(size, size));
        button->setFixedSize(size + 18, size + 18);
        return button;
    };
    stop_ = tool(QStringLiteral("stop"), tx(Text::TransportStop), 16);
    play_ = tool(QStringLiteral("play"), tx(Text::TransportPlayFromTheStart), 20);
    play_->setIcon(icons::get(QStringLiteral("play"), play_icon_color()));
    make_round(play_, QStringLiteral("playButton"), 46);
    make_round(stop_, QStringLiteral("roundButton"), 34);
    auto* follow = tool(QStringLiteral("play-on-select"), tx(Text::TransportPlayOnSelect), 16);
    make_round(follow, QStringLiteral("roundButton"), 34);
    follow->setCheckable(true);
    follow->setChecked(play_on_select());
    connect(follow, &QToolButton::toggled, this, &set_play_on_select);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(12);
    buttons->addStretch();
    buttons->addWidget(stop_);
    buttons->addWidget(play_);
    buttons->addWidget(follow);
    buttons->addStretch();

    // What the event depends on and plays: switch and state groups, game
    // parameters, then the containers and the sounds with their start. One
    // list, shrinks to nothing when the dock is low.
    plan_ = new QListWidget(this);
    plan_->setFont(scaled_font(font(), 0.9));
    plan_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    plan_->setMinimumHeight(0);
    plan_->setSelectionMode(QAbstractItemView::NoSelection);
    plan_->setFocusPolicy(Qt::NoFocus);
    plan_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    plan_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    plan_->setTextElideMode(Qt::ElideMiddle);
    plan_->viewport()->installEventFilter(this);
    // A change of a value picks again a moment later, not from the signal of
    // a list that the new pick replaces; a slider dragged as often as this.
    repick_timer_ = new QTimer(this);
    repick_timer_->setSingleShot(true);
    repick_timer_->setInterval(50);

    replacement_ = segment(tx(Text::CommonReplacement), this);
    original_ = segment(tx(Text::CommonOriginal), this);
    replacement_->setChecked(true);
    localized(replacement_, Text::TransportTheReplacedSoundPlaysFromThe, &QWidget::setToolTip);
    QFrame* versions = segmented({replacement_, original_}, this);

    auto* options = new QHBoxLayout;
    options->addWidget(versions, 1);

    auto* controls = new QVBoxLayout;
    controls->setSpacing(4);
    auto* heading = new QHBoxLayout;
    heading->addWidget(title_, 1);
    heading->addWidget(time_);
    controls->addLayout(heading);
    auto* summary = new QHBoxLayout;
    summary->setSpacing(4);
    summary->addWidget(subtitle_, 1);
    summary->addWidget(sounds_icon_);
    summary->addWidget(sounds_count_);
    summary->addWidget(actions_icon_);
    summary->addWidget(actions_count_);
    controls->addLayout(summary);
    controls->addWidget(wave_);
    controls->addLayout(buttons);
    controls->addLayout(options);
    controls->addStretch(0);

    player_panel_ = new QWidget(this);
    auto* player_layout = new QHBoxLayout(player_panel_);
    player_layout->setContentsMargins(0, 0, 0, 0);
    player_layout->setSpacing(10);
    player_layout->addLayout(controls, 1);
    player_layout->addWidget(make_volume());

    plan_panel_ = new QWidget(this);
    auto* plan_layout = new QVBoxLayout(plan_panel_);
    plan_layout->setContentsMargins(0, 0, 0, 0);
    plan_layout->setSpacing(4);
    auto* track = new QFrame(plan_panel_);
    track->setObjectName(QStringLiteral("segmented"));
    auto* filters = new QGridLayout(track);
    filter_track_ = track;
    filter_layout_ = filters;
    track->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    filters->setContentsMargins(3, 3, 3, 3);
    filters->setSpacing(3);
    auto* group = new QButtonGroup(track);
    const Text labels[] = {Text::TransportFilterAll, Text::TransportFilterStates, Text::TransportFilterSwitches,
                           Text::TransportFilterRtpcs, Text::TransportFilterTriggers, Text::TransportFilterPlan};
    for (int i = 0; i < 6; ++i) {
        auto* button = segment(tx(labels[i]), track);
        button->setChecked(i == 0);
        group->addButton(button, i);
        filters->addWidget(button, i / 3, i % 3);
    }
    track->installEventFilter(this);
    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        plan_filter_ = static_cast<PlanFilter>(id);
        filter_plan();
    });
    plan_layout->addWidget(track);
    plan_->viewport()->setAutoFillBackground(false);
    plan_layout->addWidget(block(plan_, QStringLiteral("playbackPlanBlock"), plan_panel_), 1);
    plan_panel_->setEnabled(false);

    layout_ = new QGridLayout(this);
    layout_->setContentsMargins(2, 2, 0, 2);
    layout_->setSpacing(10);
    layout_->addWidget(player_panel_, 0, 0);
    layout_->addWidget(plan_panel_, 1, 0);
    layout_->setRowStretch(1, 1);
    layout_->setColumnStretch(0, 1);

    wave_watcher_ = new QFutureWatcher<WaveData>(this);
    meter_timer_ = new QTimer(this);
    meter_timer_->setInterval(kMeterMs);
    meter_timer_->start();

    // Space anywhere in the panel, as in the lists: after a switch or a
    // slider was touched too.
    auto* space = new QShortcut(QKeySequence(Qt::Key_Space), this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(space, &QShortcut::activated, this, &Transport::stop_or_play);
    connect(play_, &QToolButton::clicked, this, &Transport::resume_or_play);
    connect(stop_, &QToolButton::clicked, &playback_, &Playback::stop);
    connect(repick_timer_, &QTimer::timeout, this, &Transport::repick);
    connect(original_, &QToolButton::toggled, this, &Transport::choose_original);
    connect(wave_, &Waveform::seek, this, [this](double fraction) {
        if (!choice_) {
            return;
        }
        if (current()) {
            playback_.seek(fraction * playback_.duration());
        } else {
            play_at(fraction * choice_->length.value_or(0.0));
        }
    });
    connect(wave_watcher_, &QFutureWatcher<WaveData>::finished, this, [this] {
        if (wave_pending_) {
            load_wave(true);
        } else if (choice_ && choice_->playable && chosen().key == wave_key_) {
            wave_->set_data(wave_watcher_->result());
        }
        update_working();
    });
    connect(&session_, &Session::content_changed, this, &Transport::content_changed);
    connect(&session_, &Session::game_parameter_asked, this, [this](std::int64_t id, double value) {
        choose_parameter(id, value);
        show_parameter(id, value);
    });
    connect(meter_timer_, &QTimer::timeout, this, &Transport::update_levels);
    connect(&playback_, &Playback::state_changed, this, &Transport::update_state);
    connect(&playback_, &Playback::position_changed, this, &Transport::update_position);
    update_state();
}

Transport::~Transport() {
    {
        const std::lock_guard lock(decode_hub_->mutex);
        decode_hub_->session = nullptr;
        decode_hub_->stop.request_stop();
        decode_hub_->batch_stop.request_stop();
    }
    wave_stop_.request_stop();
    wave_watcher_->waitForFinished();
    decode_hub_->pool.waitForDone();
}

void Transport::layout_filters() {
    const auto margins = filter_layout_->contentsMargins();
    int required = margins.left() + margins.right() + 5 * filter_layout_->horizontalSpacing();
    for (int i = 0; i < filter_layout_->count(); ++i) {
        required += filter_layout_->itemAt(i)->widget()->sizeHint().width();
    }
    const int columns = filter_track_->contentsRect().width() >= required ? 6 : 3;
    if (columns == filter_columns_) {
        return;
    }
    filter_columns_ = columns;
    QWidget* buttons[6];
    for (int i = 0; i < 6; ++i) {
        buttons[i] = filter_layout_->itemAt(0)->widget();
        filter_layout_->removeWidget(buttons[i]);
    }
    for (int i = 0; i < 6; ++i) {
        filter_layout_->addWidget(buttons[i], i / columns, i % columns);
    }
    filter_track_->updateGeometry();
}

void Transport::set_visual_mode(VisualMode mode) {
    wq::gui::set_visual_mode(mode);
    wave_->set_mode(mode);
}

void Transport::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
        update_state();
    }
}

void Transport::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const bool wide = event->size().width() >= 760;
    if (!layout_ || wide == wide_) {
        return;
    }
    wide_ = wide;
    layout_->removeWidget(plan_panel_);
    layout_->addWidget(plan_panel_, wide ? 0 : 1, wide ? 1 : 0);
    layout_->setRowStretch(0, wide ? 1 : 0);
    layout_->setRowStretch(1, wide ? 0 : 1);
    layout_->setColumnStretch(1, wide ? 1 : 0);
}

QWidget* Transport::make_volume() {
    auto* column = new QWidget(this);
    meter_ = new LevelMeter(column);
    auto* volume = new QSlider(Qt::Vertical, column);
    volume->setRange(0, 100);
    volume->setPageStep(10);

    auto* slider_box = new QVBoxLayout;
    slider_box->setContentsMargins(0, LevelMeter::kInset, 0, LevelMeter::kInset);
    slider_box->addWidget(volume);

    auto* bars = new QHBoxLayout;
    bars->setSpacing(4);
    bars->addWidget(meter_);
    bars->addLayout(slider_box);

    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addLayout(bars, 1);

    const auto show = [volume, column](int value) {
        const QSignalBlocker block(volume);
        volume->setValue(value);
        const QString tip = QStringLiteral("%1: %2%").arg(tx(Text::TransportVolume)).arg(value);
        volume->setToolTip(tip);
        column->setToolTip(tip);
    };
    show(playback_.volume());
    connect(volume, &QSlider::valueChanged, &playback_, &Playback::set_volume);
    connect(&playback_, &Playback::volume_changed, column, show);
    return column;
}

void Transport::rebuild(const wwiser::Object* replacement) {
    const bool was_current = current();
    const wwiser::Object* start = choice_ && choice_->start ? start_again(*choice_) : nullptr;
    if (start && replacement && object_id(*start) == object_id(*replacement)) {
        start = replacement;
    }
    repick_timer_->stop();
    remix_ = false;
    sounds_.clear();
    if (start) {
        memory_ = memory_before_;
        set_choice(pick_choice(*start));
        if (!was_current) {
            return;
        }
        if (!choice_->playable) {
            playback_.stop();
            return;
        }
        choice_->played = true;
        playback_.replace(chosen());
        return;
    }
    playback_.stop();
    choice_.reset();
    history_.clear();
    sounds_.clear();
    show_way();
    title_->set_full_text(tx(Text::CommonNothingSelected));
    update_summary();
    cancel_wave();
    wave_->set_data({});
    update_state();
}

void Transport::update_summary() {
    const bool picked = choice_ && !choice_->compact_subtitle.isEmpty();
    const QString full = choice_ ? choice_->subtitle : tx(Text::TransportSelectASoundOrWemSpace);
    subtitle_->set_full_text(picked ? choice_->compact_subtitle : full);
    subtitle_->setToolTip(full);
    const bool skipped = picked && choice_->pick.skipped_actions > 0;
    sounds_icon_->setVisible(picked);
    sounds_count_->setVisible(picked);
    actions_icon_->setVisible(skipped);
    actions_count_->setVisible(skipped);
    if (picked) {
        sounds_icon_->setPixmap(icons::get(QStringLiteral("sound")).pixmap(16, 16));
        sounds_count_->setText(QString::number(choice_->pick.voices.size()));
        const QString tip = tx(Text::TransportSounds).arg(choice_->pick.voices.size());
        sounds_icon_->setToolTip(tip);
        sounds_count_->setToolTip(tip);
    }
    if (skipped) {
        actions_icon_->setPixmap(icons::get(QStringLiteral("info")).pixmap(16, 16));
        actions_count_->setText(QString::number(choice_->pick.skipped_actions));
        const QString tip = tx(Text::TransportSkippedActions).arg(choice_->pick.skipped_actions);
        actions_icon_->setToolTip(tip);
        actions_count_->setToolTip(tip);
    }
}

// The same event picked again keeps the version listened to.
void Transport::set_choice(Choice choice) {
    const bool same_start = choice_ && choice.start && choice_->start == choice.start;
    choice_ = std::move(choice);
    use_original_ = same_start && use_original_ && choice_->original.has_value();
    {
        const QSignalBlocker block(original_);
        (use_original_ ? original_ : replacement_)->setChecked(true);
    }
    title_->set_full_text(choice_->title);
    update_summary();
    show_way();
    load_wave(same_start);
    update_state();
}

const Playback::Sound& Transport::chosen() const {
    return use_original_ && choice_->original ? *choice_->original : choice_->sound;
}

bool Transport::current() const {
    return choice_ && playback_.is_current(chosen().key);
}

// Space: stops the chosen sound if it plays or is paused, else plays it
// from the start. Something else playing gives way to it, or just stops
// when there is nothing to play.
void Transport::stop_or_play() {
    if (current() || !choice_ || !choice_->playable) {
        playback_.stop();
        return;
    }
    play_from_start();
}

// An event or a container played before picks again, as the game does on
// each new play.
void Transport::play_from_start() {
    history_.clear();
    if (choice_ && choice_->start && choice_->played) {
        set_choice(pick_choice(*choice_->start));
    }
    play_at(0.0);
}

void Transport::play_at(double seconds) {
    if (!choice_ || !choice_->playable) {
        playback_.stop();
        return;
    }
    choice_->played = true;
    playback_.play(chosen(), seconds);
}

// The play button toggles pause for the current sound, or starts a new one.
void Transport::resume_or_play() {
    if (current()) {
        playback_.set_paused(!playback_.paused());
        return;
    }
    play_from_start();
}

// The other version from the same moment, to compare them.
void Transport::choose_original(bool original) {
    if (!choice_) {
        return;
    }
    const bool was_current = current();
    use_original_ = original;
    load_wave();
    if (was_current) {
        playback_.replace(chosen());
    }
    update_state();
}

void Transport::load_wave(bool keep) {
    if (keep && choice_->playable && chosen().key == wave_key_) {
        return;
    }
    const bool wait = keep && choice_->playable && wave_watcher_->isRunning();
    cancel_wave();
    if (!keep || !choice_->playable) {
        wave_->set_data({});
    }
    if (!choice_->playable) {
        return;
    }
    if (wait) {
        wave_pending_ = true;
        return;
    }
    wave_stop_ = std::stop_source{};
    const auto stop = wave_stop_.get_token();
    try {
        const auto& sound = chosen();
        if (sound.make) {
            wave_key_ = sound.key;
            wave_watcher_->setFuture(QtConcurrent::run(
                [make = sound.make, stop] { return analyze_wave([&] { return make(stop); }, true, stop); }));
            return;
        }
        // The bytes of an open file are read here.
        auto bytes = std::make_shared<std::vector<std::uint8_t>>(sound.bytes());
        wave_key_ = sound.key;
        wave_watcher_->setFuture(QtConcurrent::run([bytes, name = sound.name.toStdString(), stop] {
            return analyze_wave([&] { return std::make_unique<wq::audio::Decoder>(std::move(*bytes), name); }, false,
                                stop);
        }));
    } catch (const std::exception& e) {
        cancel_wave();
        subtitle_->set_full_text(qs(e.what()));
    }
}

void Transport::cancel_wave() {
    wave_stop_.request_stop();
    wave_key_.clear();
    wave_pending_ = false;
}

QColor Transport::play_icon_color() const {
    return palette().color(QPalette::Accent).lightnessF() > 0.6 ? QColor(0x25, 0x25, 0x25) : QColor(Qt::white);
}

void Transport::update_state() {
    const bool has = choice_.has_value() && choice_->playable;
    play_->setEnabled(has);
    const bool playing = current() && !playback_.paused();
    play_->setIcon(icons::get(playing ? QStringLiteral("pause") : QStringLiteral("play"), play_icon_color()));
    play_->setIconSize(playing ? QSize(16, 16) : QSize(20, 20));
    play_->setToolTip(tx(current() ? Text::TransportPause : Text::TransportPlayFromTheStart));
    stop_->setEnabled(playback_.active());
    wave_->set_playable(has);
    const bool comparable = has && choice_->original.has_value();
    replacement_->setEnabled(comparable);
    original_->setEnabled(comparable);
    update_position(current() ? playback_.position() : 0.0);
    update_working();
}

void Transport::update_working() {
    const bool working = playback_.loading() || wave_pending_ || (!wave_key_.isEmpty() && wave_watcher_->isRunning());
    if (working != working_) {
        working_ = working;
        emit working_changed(working);
    }
}

void Transport::update_position(double seconds) {
    if (!current()) {
        seconds = 0.0;
    }
    const double duration = current() ? playback_.duration() : choice_ ? choice_->length.value_or(0.0) : 0.0;
    wave_->set_progress(duration > 0.0 ? seconds / duration : 0.0);
    time_->setText(choice_ ? QStringLiteral("%1 / %2").arg(time_text(seconds), time_text(duration)) : QString());
}

void Transport::update_levels() {
    const auto peaks = playback_.take_peaks();
    meter_->push(peaks.left, peaks.right);
    if (wave_->mode() == VisualMode::Spectrum) {
        if (current() && !playback_.paused()) {
            if (const auto spectrum = playback_.take_spectrum()) {
                wave_->push_live_spectrum(*spectrum);
            }
        } else {
            wave_->decay_live_spectrum();
        }
    }
}

}  // namespace wq::gui
