#include "player_bar.hpp"

#include "icons.hpp"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>
#include <utility>

namespace wwgui {
namespace {

constexpr int kSliderSteps = 1000;

// "1:05.3": tenths matter, most sounds are short.
QString time_text(double seconds) {
    const auto tenths = static_cast<long long>(std::floor(std::max(seconds, 0.0) * 10.0));
    return QStringLiteral("%1:%2.%3")
        .arg(tenths / 600)
        .arg(tenths / 10 % 60, 2, 10, QLatin1Char('0'))
        .arg(tenths % 10);
}

QToolButton* choice(const QString& text, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setCheckable(true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    return button;
}

}  // namespace

PlayerBar::PlayerBar(Playback& playback, Playback::Sound sound, std::optional<Playback::Sound> original,
                     std::optional<double> length, QWidget* parent)
    : QWidget(parent),
      playback_(playback),
      sound_(std::move(sound)),
      original_(std::move(original)),
      length_(length) {
    play_ = new QToolButton(this);
    play_->setAutoRaise(false);
    play_->setIconSize(QSize(18, 18));
    play_->setToolTip(tr("Играть / пауза (пробел в списке)"));

    slider_ = new QSlider(Qt::Horizontal, this);
    slider_->setRange(0, kSliderSteps);
    slider_->setPageStep(kSliderSteps / 10);

    time_ = new QLabel(this);
    time_->setObjectName(QStringLiteral("muted"));

    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(play_);
    row->addWidget(slider_, 1);
    row->addWidget(time_);

    auto* options = new QHBoxLayout;
    options->setContentsMargins(0, 0, 0, 0);
    options->setSpacing(4);
    if (original_) {
        auto* replacement = choice(tr("Замена"), this);
        auto* source = choice(tr("Оригинал"), this);
        auto* group = new QButtonGroup(this);
        group->addButton(replacement);
        group->addButton(source);
        use_original_ = playback_.is_current(original_->key);
        (use_original_ ? source : replacement)->setChecked(true);
        connect(source, &QToolButton::toggled, this, &PlayerBar::choose);
        options->addWidget(replacement);
        options->addWidget(source);
    }
    options->addStretch();
    options->addWidget(make_volume());

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addLayout(row);
    layout->addLayout(options);

    connect(play_, &QToolButton::clicked, this, &PlayerBar::toggle);
    connect(slider_, &QSlider::sliderReleased, this, &PlayerBar::seek_to_slider);
    connect(slider_, &QSlider::actionTriggered, this, [this](int action) {
        if (action != QAbstractSlider::SliderMove || !slider_->isSliderDown()) {
            seek_to_slider();  // a click on the groove or a key
        }
    });
    connect(slider_, &QSlider::sliderMoved, this, [this](int value) {
        const double duration = current() ? playback_.duration() : length_.value_or(0.0);
        time_->setText(tr("%1 / %2").arg(time_text(duration * value / kSliderSteps), time_text(duration)));
    });
    connect(&playback_, &Playback::state_changed, this, &PlayerBar::update_state);
    connect(&playback_, &Playback::position_changed, this, &PlayerBar::update_position);
    update_state();
}

// The volume is the same for every sound; each bar shows it.
QWidget* PlayerBar::make_volume() {
    auto* box = new QWidget(this);
    auto* mute = new QToolButton(box);
    mute->setAutoRaise(true);
    mute->setIconSize(QSize(16, 16));
    mute->setToolTip(tr("Без звука"));
    auto* volume = new QSlider(Qt::Horizontal, box);
    volume->setRange(0, 100);
    volume->setPageStep(10);
    volume->setFixedWidth(100);
    auto* percent = new QLabel(box);
    percent->setObjectName(QStringLiteral("muted"));
    percent->setMinimumWidth(percent->fontMetrics().horizontalAdvance(QStringLiteral("100%")));

    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addWidget(mute);
    layout->addWidget(volume);
    layout->addWidget(percent);

    const auto show = [mute, volume, percent](int value) {
        const QSignalBlocker block(volume);
        volume->setValue(value);
        percent->setText(QStringLiteral("%1%").arg(value));
        mute->setIcon(icons::get(value > 0 ? QStringLiteral("volume") : QStringLiteral("volume-off")));
    };
    show(playback_.volume());
    connect(volume, &QSlider::valueChanged, &playback_, &Playback::set_volume);
    connect(mute, &QToolButton::clicked, &playback_, &Playback::toggle_mute);
    connect(&playback_, &Playback::volume_changed, box, show);
    return box;
}

const Playback::Sound& PlayerBar::chosen() const {
    return use_original_ && original_ ? *original_ : sound_;
}

bool PlayerBar::current() const {
    return playback_.is_current(chosen().key);
}

void PlayerBar::toggle() {
    playback_.toggle(chosen());
}

// The other version from the same moment, to compare them.
void PlayerBar::choose(bool original) {
    const bool was_current = current();
    const double position = playback_.position();
    use_original_ = original;
    if (was_current) {
        playback_.play(chosen(), position);
    }
    update_state();
}

void PlayerBar::seek_to_slider() {
    const double fraction = static_cast<double>(slider_->sliderPosition()) / kSliderSteps;
    if (current()) {
        playback_.seek(fraction * playback_.duration());
    } else {
        playback_.play(chosen(), fraction * length_.value_or(0.0));
    }
}

void PlayerBar::update_state() {
    const bool playing = current() && playback_.playing();
    play_->setIcon(icons::get(playing ? QStringLiteral("pause") : QStringLiteral("play")));
    update_position(current() ? playback_.position() : 0.0);
}

void PlayerBar::update_position(double seconds) {
    if (!current()) {
        seconds = 0.0;
    }
    const double duration = current() ? playback_.duration() : length_.value_or(0.0);
    if (!slider_->isSliderDown()) {
        const QSignalBlocker block(slider_);
        slider_->setValue(duration > 0.0 ? static_cast<int>(std::lround(seconds / duration * kSliderSteps)) : 0);
    }
    time_->setText(length_ || current() ? tr("%1 / %2").arg(time_text(seconds), time_text(duration))
                                        : time_text(seconds));
}

}  // namespace wwgui
