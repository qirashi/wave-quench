#include "transport.hpp"

#include "application.hpp"
#include "icons.hpp"
#include "qt_text.hpp"
#include "session.hpp"
#include "style.hpp"

#include "audio/decoder.hpp"
#include "core/wem_info.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <exception>

namespace wwgui {
namespace {

const QString kFollowKey = QStringLiteral("transport/playOnSelect");
constexpr int kWaveBuckets = 200;
constexpr int kMeterMs = 40;
constexpr float kMeterFall = 0.80f;  // per tick
constexpr double kMeterFloorDb = -48.0;

// "1:05.3": tenths matter, most sounds are short.
QString time_text(double seconds) {
    const auto tenths = static_cast<long long>(std::floor(std::max(seconds, 0.0) * 10.0));
    return QStringLiteral("%1:%2.%3").arg(tenths / 600).arg(tenths / 10 % 60, 2, 10, QLatin1Char('0')).arg(tenths % 10);
}

// The loudest sample of each part of the sound, 0..1. On a worker thread; an
// undecodable sound has no wave (playing it reports why).
std::vector<float> wave_peaks(std::vector<std::uint8_t> bytes, std::string name) {
    std::vector<float> peaks(kWaveBuckets, 0.0f);
    try {
        wwtools::audio::Decoder decoder(std::move(bytes), std::move(name));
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

double meter_height(float level) {
    if (level <= 0.0f) {
        return 0.0;
    }
    const double db = 20.0 * std::log10(level);
    return std::clamp((db - kMeterFloorDb) / -kMeterFloorDb, 0.0, 1.0);
}

}  // namespace

// The wave of the sound with the played part in the accent; a click seeks.
class Waveform final : public QWidget {
    Q_OBJECT

public:
    explicit Waveform(QWidget* parent) : QWidget(parent) {
        setMinimumHeight(64);
        setCursor(Qt::PointingHandCursor);
        setToolTip(tr("Щелчок — перейти к месту"));
    }

    void set_peaks(std::vector<float> peaks) {
        peaks_ = std::move(peaks);
        update();
    }
    void set_progress(double progress) {
        if (std::abs(progress - progress_) > 0.0005) {
            progress_ = progress;
            update();
        }
    }

signals:
    void seek(double fraction);

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && width() > 0) {
            emit seek(std::clamp(event->position().x() / width(), 0.0, 1.0));
        }
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPainterPath frame;
        frame.addRoundedRect(QRectF(rect()), 6, 6);
        painter.fillPath(frame, palette().color(QPalette::Base));

        const QColor played = palette().color(QPalette::Accent);
        QColor rest = colors::muted();
        rest.setAlpha(150);
        const qreal middle = height() / 2.0;
        const qreal reach = height() / 2.0 - 5;
        if (peaks_.empty()) {
            painter.setPen(QPen(rest, 1));
            painter.drawLine(QPointF(6, middle), QPointF(width() - 6, middle));
            return;
        }
        constexpr qreal kStep = 3.0;
        const int bars = std::max(1, static_cast<int>((width() - 8) / kStep));
        for (int bar = 0; bar < bars; ++bar) {
            const auto from = static_cast<std::size_t>(bar * static_cast<int>(peaks_.size()) / bars);
            const auto to = std::max(from + 1, static_cast<std::size_t>((bar + 1) * static_cast<int>(peaks_.size()) / bars));
            float peak = 0.0f;
            for (std::size_t i = from; i < to && i < peaks_.size(); ++i) {
                peak = std::max(peak, peaks_[i]);
            }
            const qreal half = std::max<qreal>(1.0, std::sqrt(peak) * reach);
            const qreal x = 4 + bar * kStep;
            painter.fillRect(QRectF(x, middle - half, kStep - 1, half * 2),
                             static_cast<double>(bar) / bars < progress_ ? played : rest);
        }
    }

private:
    std::vector<float> peaks_;
    double progress_ = 0.0;
};

// Peak levels of the left and right channels in dB, falling back slowly.
class LevelMeter final : public QWidget {
public:
    explicit LevelMeter(QWidget* parent) : QWidget(parent) {
        setFixedWidth(44);
        setToolTip(tr("Уровень левого и правого канала, дБ"));
    }

    void push(float left, float right) {
        const float new_left = std::max(left, left_ * kMeterFall);
        const float new_right = std::max(right, right_ * kMeterFall);
        if (new_left != left_ || new_right != right_) {
            left_ = new_left < 0.001f ? 0.0f : new_left;
            right_ = new_right < 0.001f ? 0.0f : new_right;
            update();
        }
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF area(20, 6, 22, height() - 12);
        QFont small = font();
        small.setPointSizeF(std::max(6.5, small.pointSizeF() * 0.75));
        painter.setFont(small);
        painter.setPen(colors::muted());
        for (const int db : {0, -6, -12, -24, -48}) {
            const qreal y = area.bottom() - area.height() * (db - kMeterFloorDb) / -kMeterFloorDb;
            painter.drawText(QRectF(0, y - 7, 17, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(db));
        }
        const QColor track = palette().color(QPalette::Base);
        const auto bar = [&](qreal x, float level) {
            const QRectF whole(x, area.top(), 8, area.height());
            QPainterPath shape;
            shape.addRoundedRect(whole, 3, 3);
            painter.fillPath(shape, track);
            const qreal filled = area.height() * meter_height(level);
            if (filled <= 0) {
                return;
            }
            painter.save();
            painter.setClipPath(shape);
            QLinearGradient fill(whole.bottomLeft(), whole.topLeft());
            fill.setColorAt(0.0, colors::added());
            fill.setColorAt(0.80, colors::added());
            fill.setColorAt(0.88, colors::modified());
            fill.setColorAt(1.0, colors::error());
            painter.fillRect(QRectF(x, whole.bottom() - filled, 8, filled), fill);
            painter.restore();
        };
        bar(area.left(), left_);
        bar(area.left() + 11, right_);
    }

private:
    float left_ = 0.0f;
    float right_ = 0.0f;
};

Transport::Transport(Session& session, Playback& playback, QWidget* parent)
    : QWidget(parent), session_(session), playback_(playback) {
    title_ = new QLabel(tr("Ничего не выбрано"), this);
    title_->setFont(monoFont());
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    subtitle_ = new QLabel(tr("Выберите звук или .wem — пробел в списке играет его"), this);
    subtitle_->setObjectName(QStringLiteral("muted"));
    subtitle_->setWordWrap(true);

    wave_ = new Waveform(this);
    time_ = new QLabel(this);
    time_->setObjectName(QStringLiteral("muted"));
    time_->setFont(monoFont());
    time_->setAlignment(Qt::AlignRight);

    const auto tool = [this](const QString& icon, const QString& tip, int size) {
        auto* button = new QToolButton(this);
        button->setIcon(icons::get(icon));
        button->setToolTip(tip);
        button->setIconSize(QSize(size, size));
        button->setFixedSize(size + 18, size + 18);
        return button;
    };
    stop_ = tool(QStringLiteral("stop"), tr("Стоп"), 14);
    play_ = tool(QStringLiteral("play"), tr("Играть / пауза (пробел в списке)"), 20);
    loop_ = tool(QStringLiteral("loop"), tr("Повторять"), 15);
    loop_->setCheckable(true);
    play_->setObjectName(QStringLiteral("playButton"));
    play_->setFixedSize(46, 46);
    for (auto* button : {stop_, loop_}) {
        button->setObjectName(QStringLiteral("roundButton"));
        button->setFixedSize(34, 34);
    }

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(12);
    buttons->addStretch();
    buttons->addWidget(stop_);
    buttons->addWidget(play_);
    buttons->addWidget(loop_);
    buttons->addStretch();

    replacement_ = new QToolButton(this);
    replacement_->setText(tr("Замена"));
    original_ = new QToolButton(this);
    original_->setText(tr("Оригинал"));
    auto* versions = new QButtonGroup(this);
    for (auto* button : {replacement_, original_}) {
        button->setCheckable(true);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        versions->addButton(button);
    }
    replacement_->setChecked(true);
    replacement_->setToolTip(tr("Заменённый звук слушается с той же позиции"));
    auto* choices = new QHBoxLayout;
    choices->setSpacing(4);
    choices->addWidget(replacement_);
    choices->addWidget(original_);

    follow_ = new QCheckBox(tr("Играть при выборе"), this);
    follow_->setChecked(settings().value(kFollowKey, true).toBool());

    auto* controls = new QVBoxLayout;
    controls->setSpacing(6);
    controls->addWidget(title_);
    controls->addWidget(subtitle_);
    controls->addWidget(wave_);
    controls->addWidget(time_);
    controls->addLayout(buttons);
    controls->addLayout(choices);
    controls->addWidget(follow_);
    controls->addStretch();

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
    volume->setToolTip(tr("Громкость"));
    auto* percent = new QLabel(column);
    percent->setObjectName(QStringLiteral("muted"));
    percent->setAlignment(Qt::AlignCenter);
    auto* mute = new QToolButton(column);
    mute->setAutoRaise(true);
    mute->setToolTip(tr("Без звука"));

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

std::optional<Transport::Choice> Transport::choice_for(const Target& target) const {
    const auto& workspace = session_.workspace();
    const auto media_choice = [&](std::int64_t id, const QString& subtitle) -> std::optional<Choice> {
        const auto copy = workspace.preferred_copy(id);
        if (!copy) {
            return std::nullopt;
        }
        Choice choice{playback_.media(id), playback_.original_media(id), QStringLiteral("%1.wem").arg(id), subtitle,
                      std::nullopt};
        try {
            if (const auto info = wwtools::read_wem_info(workspace.media_bytes(*copy))) {
                choice.length = info->seconds();
            }
        } catch (const std::exception& e) {
            choice.subtitle = qs(e.what());
        }
        if (copy->prefetch && !choice.original) {
            choice.subtitle += tr(" · в банке только начало");
        }
        return choice;
    };
    switch (target.kind) {
        case Target::Kind::Media: {
            const auto copy = workspace.preferred_copy(target.media);
            if (!copy) {
                return std::nullopt;
            }
            const auto owners = workspace.media_owners(target.media);
            return media_choice(target.media, owners.empty() ? qs(workspace.location_name(*copy))
                                                             : tr("%1 · %2").arg(object_kind_text(*owners.front()),
                                                                                 object_title(*owners.front())));
        }
        case Target::Kind::Object: {
            // The first .wem it plays that is loaded.
            for (const auto& ref : workspace.hierarchy().media(*target.object)) {
                if (workspace.preferred_copy(ref.source_id)) {
                    return media_choice(ref.source_id, tr("%1 · %2").arg(object_kind_text(*ref.owner),
                                                                         object_title(*ref.owner)));
                }
            }
            return std::nullopt;
        }
        case Target::Kind::PackageEntry: {
            if (target.table != wwiser::PackageTable::Sounds || !target.entry) {
                return std::nullopt;
            }
            const auto entry = *target.entry;
            const auto package = target.package;
            const auto& file = workspace.packages()[package];
            Choice choice;
            choice.sound = {QStringLiteral("pck:%1:%2:%3").arg(package).arg(entry.language_id).arg(entry.id),
                            QStringLiteral("%1.wem").arg(entry.id), [&workspace, package, entry] {
                                const auto bytes = workspace.packages().at(package).package->bytes(entry);
                                return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
                            }};
            choice.title = QStringLiteral("%1.wem").arg(entry.id);
            choice.subtitle = tr("%1 · %2").arg(qs(file.input.file.filename()),
                                                qs(workspace.language_name({wwtools::FileKind::Package, package},
                                                                           entry.language_id)));
            try {
                if (const auto info = wwtools::read_wem_info(file.package->bytes(entry))) {
                    choice.length = info->seconds();
                }
            } catch (const std::exception& e) {
                choice.subtitle = qs(e.what());
            }
            return choice;
        }
        default: return std::nullopt;
    }
}

void Transport::choose(const Target& target) {
    // Only one sound; a container or an event is played with Space.
    const bool sound = target.kind == Target::Kind::Media || target.kind == Target::Kind::PackageEntry ||
                       (target.kind == Target::Kind::Object &&
                        (target.object->name() == "CAkSound" || target.object->name() == "CAkMusicTrack"));
    if (!sound) {
        return;
    }
    auto choice = choice_for(target);
    if (!choice || (choice_ && choice_->sound.key == choice->sound.key)) {
        return;
    }
    set_choice(std::move(*choice));
    if (follow_->isChecked()) {
        playback_.play(chosen());
    }
}

void Transport::play(const Target& target) {
    auto choice = choice_for(target);
    if (!choice) {
        return;
    }
    if (choice_ && choice_->sound.key == choice->sound.key) {
        toggle();
        return;
    }
    set_choice(std::move(*choice));
    playback_.play(chosen());
}

void Transport::rebuild() {
    choice_.reset();
    title_->setText(tr("Ничего не выбрано"));
    subtitle_->setText(tr("Выберите звук или .wem — пробел в списке играет его"));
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
    title_->setText(choice_->title);
    subtitle_->setText(choice_->subtitle);
    load_wave();
    update_state();
}

const Playback::Sound& Transport::chosen() const {
    return use_original_ && choice_->original ? *choice_->original : choice_->sound;
}

bool Transport::current() const {
    return choice_ && playback_.is_current(chosen().key);
}

void Transport::toggle() {
    if (choice_) {
        playback_.toggle(chosen());
    }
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
    wave_key_ = chosen().key;
    try {
        wave_watcher_->setFuture(QtConcurrent::run(wave_peaks, chosen().bytes(), chosen().name.toStdString()));
    } catch (const std::exception& e) {
        subtitle_->setText(qs(e.what()));
    }
}

void Transport::update_state() {
    const bool has = choice_.has_value();
    play_->setEnabled(has);
    stop_->setEnabled(has);
    wave_->setEnabled(has);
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
    time_->setText(choice_ ? tr("%1 / %2").arg(time_text(seconds), time_text(duration)) : QString());
}

void Transport::update_levels() {
    const auto peaks = playback_.take_peaks();
    meter_->push(peaks.left, peaks.right);
}

}  // namespace wwgui

#include "transport.moc"
