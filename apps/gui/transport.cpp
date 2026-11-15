#include "transport.h"
#include "transport_parts.h"

#include "application.h"
#include "buttons.h"
#include "gui_text.h"
#include "icons.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <exception>
#include <wwiser/wem.h>

namespace wq::gui {
namespace {

const QString kFollowKey = QStringLiteral("transport/playOnSelect");
constexpr int kWaveBuckets = 200;
constexpr int kMeterMs = 40;


// The loudest sample of each part of the sound, 0..1. On a worker thread; an
// undecodable sound has no wave (playing it reports why).
std::vector<float> wave_peaks(std::vector<std::uint8_t> bytes, std::string name) {
    std::vector<float> peaks(kWaveBuckets, 0.0f);
    try {
        wq::audio::Decoder decoder(std::move(bytes), std::move(name));
        const auto& format = decoder.format();
        const auto total = std::max<std::int64_t>(format.samples, 1);
        const auto channels = static_cast<std::size_t>(format.channels);
        std::vector<float> buffer(4096 * channels);
        std::int64_t frame = 0;
        while (const auto frames = decoder.read(buffer)) {
            for (std::size_t i = 0; i < frames; ++i, ++frame) {
                auto& peak = peaks[static_cast<std::size_t>(std::min<std::int64_t>(frame * kWaveBuckets / total,
                                                                                     kWaveBuckets - 1))];
                for (std::size_t c = 0; c < channels; ++c) {
                    peak = std::max(peak, std::abs(buffer[i * channels + c]));
                }
            }
        }
    } catch (const std::exception&) {
        return {};
    }
    return peaks;
}

}  // namespace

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
    stop_ = tool(QStringLiteral("stop"), tx(Text::TransportStop), 14);
    play_ = tool(QStringLiteral("play"), tx(Text::TransportPlayPauseSpaceInAList), 20);
    loop_ = tool(QStringLiteral("loop"), tx(Text::TransportLoop), 15);
    loop_->setCheckable(true);
    another_ = tool(QStringLiteral("random"), tx(Text::TransportAnotherVariant), 15);
    make_round(play_, QStringLiteral("playButton"), 46);
    make_round(stop_, QStringLiteral("roundButton"), 34);
    make_round(loop_, QStringLiteral("roundButton"), 34);
    make_round(another_, QStringLiteral("roundButton"), 34);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(12);
    buttons->addStretch();
    buttons->addWidget(stop_);
    buttons->addWidget(play_);
    buttons->addWidget(loop_);
    buttons->addWidget(another_);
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
    // A change of a value picks again a moment later: not while a slider is
    // dragged, nor from the signal of a list that the new pick replaces.
    repick_timer_ = new QTimer(this);
    repick_timer_->setSingleShot(true);
    repick_timer_->setInterval(120);

    replacement_ = segment(tx(Text::CommonReplacement), this);
    original_ = segment(tx(Text::CommonOriginal), this);
    replacement_->setChecked(true);
    replacement_->setToolTip(tx(Text::TransportTheReplacedSoundPlaysFromThe));
    QFrame* versions = segmented({replacement_, original_}, this);

    follow_ = new QCheckBox(tx(Text::TransportPlayOnSelect), this);
    follow_->setChecked(settings().value(kFollowKey, false).toBool());

    auto* options = new QHBoxLayout;
    options->setSpacing(8);
    options->addWidget(versions, 1);
    options->addWidget(follow_);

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

    connect(play_, &QToolButton::clicked, this, &Transport::toggle);
    connect(stop_, &QToolButton::clicked, &playback_, &Playback::stop);
    connect(another_, &QToolButton::clicked, this, [this] { another_variant(false); });
    connect(repick_timer_, &QTimer::timeout, this, &Transport::repick);
    connect(loop_, &QToolButton::toggled, &playback_, &Playback::set_loop);
    connect(original_, &QToolButton::toggled, this, &Transport::choose_original);
    connect(follow_, &QCheckBox::toggled, this, [](bool on) { settings().setValue(kFollowKey, on); });
    connect(wave_, &Waveform::seek, this, [this](double fraction) {
        if (!choice_) {
            return;
        }
        if (current()) {
            playback_.seek(fraction * playback_.duration());
        } else {
            playback_.play(chosen(), fraction * choice_->length.value_or(0.0));
        }
    });
    connect(wave_watcher_, &QFutureWatcher<std::vector<float>>::finished, this, [this] {
        if (choice_ && chosen().key == wave_key_) {
            wave_->set_peaks(wave_watcher_->result());
        }
    });
    connect(meter_timer_, &QTimer::timeout, this, &Transport::update_levels);
    connect(&playback_, &Playback::state_changed, this, &Transport::update_state);
    connect(&playback_, &Playback::position_changed, this, &Transport::update_position);
    update_state();
}

QWidget* Transport::make_volume() {
    auto* column = new QWidget(this);
    meter_ = new LevelMeter(column);
    auto* volume = new QSlider(Qt::Vertical, column);
    volume->setObjectName(QStringLiteral("volume"));
    volume->setRange(0, 100);
    volume->setPageStep(10);
    volume->setToolTip(tx(Text::TransportVolume));
    auto* percent = new QLabel(column);
    percent->setObjectName(QStringLiteral("muted"));
    percent->setAlignment(Qt::AlignCenter);
    auto* mute = new QToolButton(column);
    mute->setAutoRaise(true);
    mute->setToolTip(tx(Text::TransportMute));

    auto* bars = new QHBoxLayout;
    bars->setSpacing(4);
    bars->addWidget(meter_);
    bars->addWidget(volume);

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
    choice_.reset();
    show_way();
    title_->set_full_text(tx(Text::CommonNothingSelected));
    subtitle_->setText(tx(Text::TransportSelectASoundOrWemSpace));
    wave_->set_peaks({});
    update_state();
}

void Transport::set_choice(Choice choice) {
    choice_ = std::move(choice);
    use_original_ = false;
    {
        const QSignalBlocker block(original_);
        replacement_->setChecked(true);
    }
    title_->set_full_text(choice_->title);
    subtitle_->setText(choice_->subtitle);
    show_way();
    load_wave();
    update_state();
}

const Playback::Sound& Transport::chosen() const {
    return use_original_ && choice_->original ? *choice_->original : choice_->sound;
}

bool Transport::current() const {
    return choice_ && playback_.is_current(chosen().key);
}

// An event played to the end picks again, as the game does on each play.
void Transport::toggle() {
    if (!choice_ || !choice_->playable) {
        return;
    }
    if (choice_->start && current() && playback_.finished()) {
        another_variant(true);
        return;
    }
    playback_.toggle(chosen());
}

// The other version from the same moment, to compare them.
void Transport::choose_original(bool original) {
    if (!choice_) {
        return;
    }
    const bool was_current = current();
    const double position = playback_.position();
    use_original_ = original;
    load_wave();
    if (was_current) {
        playback_.play(chosen(), position);
    }
    update_state();
}

void Transport::load_wave() {
    wave_->set_peaks({});
    if (!choice_->playable) {
        return;
    }
    wave_key_ = chosen().key;
    try {
        wave_watcher_->setFuture(QtConcurrent::run(wave_peaks, chosen().bytes(), chosen().name.toStdString()));
    } catch (const std::exception& e) {
        subtitle_->setText(qs(e.what()));
    }
}

void Transport::update_state() {
    const bool has = choice_.has_value() && choice_->playable;
    play_->setEnabled(has);
    stop_->setEnabled(has);
    wave_->setEnabled(has);
    another_->setEnabled(choice_ && choice_->start);
    const bool comparable = has && choice_->original.has_value();
    replacement_->setEnabled(comparable);
    original_->setEnabled(comparable);
    play_->setIcon(icons::get(current() && playback_.playing() ? QStringLiteral("pause") : QStringLiteral("play"),
                              QColor(Qt::white)));
    update_position(current() ? playback_.position() : 0.0);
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
