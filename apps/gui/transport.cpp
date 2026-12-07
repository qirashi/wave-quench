#include "transport.h"
#include "transport_parts.h"

#include "application.h"
#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "core/parallel.h"
#include "icons/icons.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QShortcut>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <memory>
#include <span>

namespace wq::gui {
namespace {

const QString kFollowKey = QStringLiteral("transport/playOnSelect");
constexpr int kWaveBuckets = 200;
constexpr int kMeterMs = 40;

constexpr std::size_t kWaveParts = 8;  // of a mix, made at once on several cores

using SoundMaker = std::function<std::unique_ptr<wq::audio::SoundSource>()>;

// The loudest sample in each of the buckets [first, end) of the wave.
void add_peaks(wq::audio::SoundSource& sound, std::size_t first, std::size_t end, std::vector<float>& peaks,
               std::stop_token stop) {
    const auto& format = sound.format();
    const auto total = std::max<std::int64_t>(format.samples, 1);
    const auto buckets = static_cast<std::int64_t>(peaks.size());
    const auto frame_of = [&](std::size_t bucket) {
        return (static_cast<std::int64_t>(bucket) * total + buckets - 1) / buckets;
    };
    std::int64_t frame = frame_of(first);
    const std::int64_t last = frame_of(end);
    if (frame > 0) {
        sound.seek(frame);
    }
    const auto channels = static_cast<std::size_t>(format.channels);
    std::vector<float> buffer(4096 * channels);
    while (frame < last && !stop.stop_requested()) {
        const auto want = static_cast<std::size_t>(std::min<std::int64_t>(4096, last - frame));
        const auto frames = sound.read(std::span(buffer).first(want * channels));
        if (frames == 0) {
            break;
        }
        for (std::size_t i = 0; i < frames; ++i, ++frame) {
            const auto bucket = std::clamp<std::int64_t>(frame * buckets / total, static_cast<std::int64_t>(first),
                                                         static_cast<std::int64_t>(end) - 1);
            auto& peak = peaks[static_cast<std::size_t>(bucket)];
            for (std::size_t c = 0; c < channels; ++c) {
                peak = std::max(peak, std::abs(buffer[i * channels + c]));
            }
        }
    }
}

// The loudest sample of each part of the sound, 0..1. On a worker thread; a
// sound that can't be made has no wave (playing it reports why). A mix is
// made in parts at once: it seeks without decoding.
std::vector<float> wave_peaks(const SoundMaker& make, bool in_parts, std::stop_token stop) {
    std::vector<float> peaks(kWaveBuckets, 0.0f);
    try {
        const std::size_t parts = in_parts ? kWaveParts : 1;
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
        wq::parallel_for(
            parts,
            [&](std::size_t part) {
                add_peaks(*sounds[part], part * kWaveBuckets / parts, (part + 1) * kWaveBuckets / parts, peaks, stop);
            },
            stop);
    } catch (const std::exception&) {
        return {};
    }
    if (stop.stop_requested()) {
        return {};
    }
    return peaks;
}

}  // namespace

bool play_on_select() {
    return settings().value(kFollowKey, false).toBool();
}

void set_play_on_select(bool on) {
    settings().setValue(kFollowKey, on);
}

Transport::Transport(Session& session, Playback& playback, QWidget* parent)
    : QWidget(parent), session_(session), playback_(playback) {
    title_ = new ElidedLabel(this);
    title_->setFont(scaled_font(font(), 1.0, true));
    title_->set_full_text(tx(Text::CommonNothingSelected));
    subtitle_ = new QLabel(tx(Text::TransportSelectASoundOrWemSpace), this);
    subtitle_->setObjectName(QStringLiteral("muted"));
    subtitle_->setFont(scaled_font(font(), 0.9));
    subtitle_->setWordWrap(true);

    wave_ = new Waveform(this);
    wave_->setMinimumHeight(44);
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
    play_->setIcon(icons::get(QStringLiteral("play"), QColor(Qt::white)));
    pause_ = tool(QStringLiteral("pause"), tx(Text::TransportPause), 16);
    pause_->setCheckable(true);
    make_round(play_, QStringLiteral("playButton"), 46);
    make_round(stop_, QStringLiteral("roundButton"), 34);
    make_round(pause_, QStringLiteral("roundButton"), 34);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(12);
    buttons->addStretch();
    buttons->addWidget(stop_);
    buttons->addWidget(play_);
    buttons->addWidget(pause_);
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
    plan_->hide();
    plan_->viewport()->installEventFilter(this);
    // A change of a value picks again a moment later, not from the signal of
    // a list that the new pick replaces; a slider dragged as often as this.
    repick_timer_ = new QTimer(this);
    repick_timer_->setSingleShot(true);
    repick_timer_->setInterval(50);

    replacement_ = segment(tx(Text::CommonReplacement), this);
    original_ = segment(tx(Text::CommonOriginal), this);
    replacement_->setChecked(true);
    replacement_->setToolTip(tx(Text::TransportTheReplacedSoundPlaysFromThe));
    QFrame* versions = segmented({replacement_, original_}, this);

    auto* options = new QHBoxLayout;
    options->addWidget(versions, 1);

    auto* controls = new QVBoxLayout;
    controls->setSpacing(4);
    controls->addWidget(title_);
    controls->addWidget(subtitle_);
    controls->addWidget(wave_);
    controls->addWidget(time_);
    controls->addLayout(buttons);
    controls->addLayout(options);
    controls->addWidget(plan_, 1);
    controls->addStretch(0);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(2, 2, 0, 2);
    layout->setSpacing(10);
    layout->addLayout(controls, 1);
    layout->addWidget(make_volume());

    wave_watcher_ = new QFutureWatcher<std::vector<float>>(this);
    meter_timer_ = new QTimer(this);
    meter_timer_->setInterval(kMeterMs);
    meter_timer_->start();

    // Space anywhere in the panel, as in the lists: after a switch or a
    // slider was touched too.
    auto* space = new QShortcut(QKeySequence(Qt::Key_Space), this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(space, &QShortcut::activated, this, &Transport::stop_or_play);
    connect(play_, &QToolButton::clicked, this, &Transport::resume_or_play);
    connect(pause_, &QToolButton::clicked, this, &Transport::toggle_pause);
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
    connect(wave_watcher_, &QFutureWatcher<std::vector<float>>::finished, this, [this] {
        if (wave_pending_) {
            load_wave(true);
        } else if (choice_ && choice_->playable && chosen().key == wave_key_) {
            wave_->set_peaks(wave_watcher_->result());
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
    wave_stop_.request_stop();
}

QWidget* Transport::make_volume() {
    auto* column = new QWidget(this);
    meter_ = new LevelMeter(column);
    auto* volume = new QSlider(Qt::Vertical, column);
    volume->setRange(0, 100);
    volume->setPageStep(10);
    volume->setToolTip(tx(Text::TransportVolume));
    auto* percent = new QLabel(column);
    percent->setObjectName(QStringLiteral("muted"));
    percent->setAlignment(Qt::AlignCenter);
    auto* mute = new QToolButton(column);
    mute->setAutoRaise(true);
    mute->setToolTip(tx(Text::TransportMute));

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
    layout->addWidget(percent);
    layout->addWidget(mute, 0, Qt::AlignHCenter);

    const auto show = [volume, percent, mute](int value) {
        const QSignalBlocker block(volume);
        volume->setValue(value);
        percent->setText(QStringLiteral("%1%").arg(value));
        mute->setIcon(icons::get(value > 0 ? QStringLiteral("volume") : QStringLiteral("volume-off")));
    };
    show(playback_.volume());
    connect(volume, &QSlider::valueChanged, &playback_, &Playback::set_volume);
    connect(mute, &QToolButton::clicked, &playback_, &Playback::toggle_mute);
    connect(&playback_, &Playback::volume_changed, column, show);
    return column;
}

void Transport::rebuild() {
    const bool was_current = current();
    const wwiser::Object* start = choice_ && choice_->start ? start_again(*choice_) : nullptr;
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
    subtitle_->setText(tx(Text::TransportSelectASoundOrWemSpace));
    cancel_wave();
    wave_->set_peaks({});
    update_state();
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
    subtitle_->setText(choice_->subtitle);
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

// The play button: a pause goes on, otherwise from the start.
void Transport::resume_or_play() {
    if (current() && playback_.paused()) {
        playback_.set_paused(false);
        return;
    }
    play_from_start();
}

void Transport::toggle_pause() {
    if (current()) {
        playback_.set_paused(!playback_.paused());
    }
    update_state();  // the button stays checked only while paused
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
        wave_->set_peaks({});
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
                [make = sound.make, stop] { return wave_peaks([&] { return make(stop); }, true, stop); }));
            return;
        }
        // The bytes of an open file are read here.
        auto bytes = std::make_shared<std::vector<std::uint8_t>>(sound.bytes());
        wave_key_ = sound.key;
        wave_watcher_->setFuture(QtConcurrent::run([bytes, name = sound.name.toStdString(), stop] {
            return wave_peaks([&] { return std::make_unique<wq::audio::Decoder>(std::move(*bytes), name); }, false,
                              stop);
        }));
    } catch (const std::exception& e) {
        cancel_wave();
        subtitle_->setText(qs(e.what()));
    }
}

void Transport::cancel_wave() {
    wave_stop_.request_stop();
    wave_key_.clear();
    wave_pending_ = false;
}

void Transport::update_state() {
    const bool has = choice_.has_value() && choice_->playable;
    play_->setEnabled(has);
    pause_->setEnabled(current());
    pause_->setChecked(current() && playback_.paused());
    stop_->setEnabled(playback_.active());
    wave_->setEnabled(has);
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
}

}  // namespace wq::gui
