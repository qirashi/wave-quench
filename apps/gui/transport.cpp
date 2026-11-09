#include "transport.h"

#include "application.h"
#include "buttons.h"
#include "gui_text.h"
#include "icons.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "audio/mixdown.h"
#include "audio/wav_file.h"
#include "core/node_text.h"
#include "core/wem_info.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <exception>
#include <stdexcept>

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
        setToolTip(tx(Text::TransportClickToGoToThePlace));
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
        setToolTip(tx(Text::TransportLeftAndRightChannelLevelDB));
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

// One line cut in the middle to the width, so a long name doesn't widen
// the dock; the whole of it is in the tooltip.
class ElidedLabel final : public QLabel {
public:
    explicit ElidedLabel(QWidget* parent) : QLabel(parent) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }

    void set_full_text(const QString& text) {
        full_ = text;
        setToolTip(text);
        elide();
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        elide();
    }

private:
    void elide() { setText(fontMetrics().elidedText(full_, Qt::ElideMiddle, std::max(width(), 20))); }

    QString full_;
};

namespace {

QFont scaled_font(const QFont& base, double scale, bool bold = false) {
    QFont font = base;
    font.setPointSizeF(std::max(6.5, font.pointSizeF() * scale));
    font.setBold(bold);
    return font;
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

namespace {

// A sound or a music track plays its own .wem; events and containers pick one.
bool plays_itself(const wwiser::Object& object) {
    return object.name() == "CAkSound" || object.name() == "CAkMusicTrack";
}

bool picks(const wwiser::Object& object) {
    const auto category = object_category(object);
    return !plays_itself(object) && (category == Category::Events || category == Category::Actions ||
                                     category == Category::Sounds || category == Category::Music);
}

QString value_name(const wwiser::Field& field) {
    const auto name = wwtools::id_name(field);
    return name.empty() ? QStringLiteral("#%1").arg(field.int_value()) : qs(name);
}

}  // namespace

std::optional<Transport::Choice> Transport::media_choice(std::int64_t id, const QString& subtitle) const {
    const auto& workspace = session_.workspace();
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
        choice.subtitle += tx(Text::TransportOnlyTheStartIsInThe);
    }
    return choice;
}

// What the event or container plays now, as the game would pick it, mixed
// into one sound.
std::optional<Transport::Choice> Transport::pick_choice(const wwiser::Object& start) {
    const auto& workspace = session_.workspace();
    const wwtools::MediaLength length = [&workspace](std::int64_t id) -> std::optional<double> {
        const auto copy = workspace.preferred_copy(id);
        if (!copy) {
            return std::nullopt;
        }
        try {
            if (const auto info = wwtools::read_wem_info(workspace.media_bytes(*copy))) {
                return info->seconds().value_or(0.0);
            }
        } catch (const std::exception&) {
            return 0.0;  // unknown length: the mix finds it when decoding, or reports the error
        }
        return 0.0;
    };
    memory_before_ = memory_;
    game_.parameter_defaults = wwtools::parameter_defaults(workspace.roots());
    auto pick = wwtools::pick_sound(workspace.hierarchy(), start, game_, length, memory_);
    // A state the event sets stays set in the game, for the next events too.
    for (const auto& [group, value] : pick.set.states) {
        game_.states[group] = value;
    }
    if (pick.voices.empty() && pick.steps.empty() && pick.groups.empty() && pick.parameters.empty()) {
        return std::nullopt;
    }
    QString where = QStringLiteral("%1 · %2 · %3")
                        .arg(object_kind_text(start), qs(start.root().filename()),
                             tx(Text::TransportSounds).arg(pick.voices.size()));
    if (pick.skipped_actions > 0) {
        where += QStringLiteral(" · ") + tx(Text::TransportSkippedActions).arg(pick.skipped_actions);
    }
    Choice choice;
    choice.title = object_title(start);
    choice.start = &start;
    if (pick.voices.empty()) {
        choice.sound = {QStringLiteral("none"), {}, [] { return std::vector<std::uint8_t>{}; }};
        choice.subtitle = QStringLiteral("%1 · %2").arg(where, tx(Text::TransportNothingLoadedPlays));
        choice.playable = false;
    } else {
        double end = 0;
        bool replaced = false;
        for (const auto& voice : pick.voices) {
            end = std::max(end, voice.stop());
            replaced = replaced || playback_.original_media(voice.media.source_id).has_value();
        }
        const int serial = ++mix_serial_;
        choice.sound = mix_sound(pick, false, serial);
        if (replaced) {
            choice.original = mix_sound(pick, true, serial);
        }
        choice.subtitle = where;
        choice.length = end;
    }
    choice.pick = std::move(pick);
    return choice;
}

Playback::Sound Transport::mix_sound(const wwtools::Pick& pick, bool original, int serial) {
    std::vector<wwtools::audio::MixVoice> voices;
    std::vector<Playback::Sound> sources;
    for (const auto& voice : pick.voices) {
        const auto id = voice.media.source_id;
        sources.push_back(original ? playback_.original_media(id).value_or(playback_.media(id)) : playback_.media(id));
        voices.push_back({{}, sources.back().name.toStdString(), voice.start, voice.volume_db, voice.pitch_cents,
                          voice.offset, voice.plays, voice.fade_in, voice.fade_out, voice.end});
    }
    auto cache = std::make_shared<std::vector<std::uint8_t>>();
    const QString key = QStringLiteral("mix:%1:%2").arg(serial).arg(original ? 1 : 0);
    return {key, QStringLiteral("mix.wav"), [this, cache, voices = std::move(voices), sources = std::move(sources)] {
                if (cache->empty()) {
                    auto filled = voices;
                    for (std::size_t i = 0; i < filled.size(); ++i) {
                        filled[i].bytes = sources[i].bytes();
                    }
                    const auto mix = wwtools::audio::mix_voices(filled);
                    for (const auto& error : mix.errors) {
                        session_.log(wwiser::LogLevel::Error, tx(Text::PlaybackSound).arg(qs(error)));
                    }
                    if (mix.pcm.samples.empty()) {
                        throw std::runtime_error("no sound of the event could be decoded");
                    }
                    *cache = wwtools::audio::wav_file(mix.pcm, wwtools::audio::WavSample::Pcm16);
                }
                return *cache;
            },
            pick.loop};
}

std::optional<Transport::Choice> Transport::choice_for(const Target& target) {
    const auto& workspace = session_.workspace();
    switch (target.kind) {
        case Target::Kind::Media: {
            const auto copy = workspace.preferred_copy(target.media);
            if (!copy) {
                return std::nullopt;
            }
            const auto owners = workspace.media_owners(target.media);
            return media_choice(target.media, owners.empty() ? qs(workspace.location_name(*copy))
                                                             : QStringLiteral("%1 · %2").arg(object_kind_text(*owners.front()),
                                                                                 object_title(*owners.front())));
        }
        case Target::Kind::Object: {
            if (picks(*target.object)) {
                return pick_choice(*target.object);
            }
            // The first .wem it plays that is loaded.
            for (const auto& ref : workspace.hierarchy().media(*target.object)) {
                if (workspace.preferred_copy(ref.source_id)) {
                    return media_choice(ref.source_id, QStringLiteral("%1 · %2").arg(object_kind_text(*ref.owner),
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
            choice.subtitle = QStringLiteral("%1 · %2").arg(qs(file.input.file.filename()),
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

// The same event or container is chosen again: it keeps the variant picked.
bool Transport::same_choice(const Target& target) const {
    return choice_ && choice_->start && target.kind == Target::Kind::Object && choice_->start == target.object;
}

void Transport::choose(const Target& target) {
    const bool playable = target.kind == Target::Kind::Media || target.kind == Target::Kind::PackageEntry ||
                          target.kind == Target::Kind::Object;
    if (!playable || same_choice(target)) {
        return;
    }
    auto choice = choice_for(target);
    if (!choice || (choice_ && !choice->start && !choice_->start && choice_->sound.key == choice->sound.key)) {
        return;
    }
    set_choice(std::move(*choice));
    if (follow_->isChecked() && choice_->playable) {
        playback_.play(chosen());
    }
}

void Transport::play(const Target& target) {
    if (same_choice(target)) {
        toggle();
        return;
    }
    auto choice = choice_for(target);
    if (!choice) {
        return;
    }
    if (choice_ && !choice->start && !choice_->start && choice_->sound.key == choice->sound.key) {
        toggle();
        return;
    }
    set_choice(std::move(*choice));
    if (choice_->playable) {
        playback_.play(chosen());
    }
}

void Transport::another_variant(bool play) {
    if (!choice_ || !choice_->start) {
        return;
    }
    const bool was_playing = play || (current() && playback_.playing());
    auto choice = pick_choice(*choice_->start);
    if (!choice) {
        return;
    }
    set_choice(std::move(*choice));
    if (was_playing && choice_->playable) {
        playback_.play(chosen());
    }
}

void Transport::repick() {
    if (!choice_ || !choice_->start) {
        return;
    }
    const bool was_playing = current() && playback_.playing();
    const double position = current() ? playback_.position() : 0.0;
    const int scroll = plan_->verticalScrollBar()->value();
    memory_ = memory_before_;
    auto choice = pick_choice(*choice_->start);
    if (!choice) {
        return;
    }
    set_choice(std::move(*choice));
    plan_->verticalScrollBar()->setValue(scroll);
    if (was_playing && choice_->playable) {
        playback_.play(chosen(), std::min(position, choice_->length.value_or(position)));
    }
}

void Transport::choose_group(bool state, std::int64_t group, std::optional<std::int64_t> value) {
    auto& values = state ? game_.states : game_.switches;
    if (value) {
        values[group] = *value;
    } else {
        values.erase(group);
    }
    repick_timer_->start();
}

// Name of a switch, state or game parameter from the loaded names, else "#id".
QString Transport::id_text(std::int64_t id) const {
    if (const auto* names = session_.workspace().names()) {
        if (const auto* row = names->row(id)) {
            for (const auto* name : {&row->hashname, &row->guidname, &row->objpath, &row->path}) {
                if (*name && !(*name)->empty()) {
                    return qs(**name);
                }
            }
        }
    }
    return QStringLiteral("#%1").arg(id);
}

void Transport::add_row(QWidget* row) {
    auto* item = new QListWidgetItem(plan_);
    item->setSizeHint(QSize(0, row->sizeHint().height()));
    // The list makes a row as wide as its widest line: kept to what is seen.
    row->setMaximumWidth(plan_->viewport()->width());
    plan_->setItemWidget(item, row);
}

bool Transport::eventFilter(QObject* watched, QEvent* event) {
    if (watched == plan_->viewport() && event->type() == QEvent::Resize) {
        for (int i = 0; i < plan_->count(); ++i) {
            if (QWidget* row = plan_->itemWidget(plan_->item(i))) {
                row->setMaximumWidth(plan_->viewport()->width());
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

// A switch or state group: its values to choose, the default first.
QWidget* Transport::group_row(const wwtools::GroupUse& group) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(2, 1, 2, 1);
    layout->setSpacing(6);
    const QFont small = scaled_font(font(), 0.9);
    auto* label = new ElidedLabel(row);
    label->setFont(small);
    label->set_full_text(tx(group.state ? Text::TransportGroupState : Text::TransportGroupSwitch).arg(id_text(group.id)));
    auto* values = new QComboBox(row);
    values->setFont(small);
    values->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    values->setMinimumContentsLength(6);
    values->addItem(tx(Text::TransportGroupDefault));
    for (const auto& value : group.values) {
        QString text = id_text(value.id);
        // Without a name the value is told by what it plays.
        if (text.startsWith(QLatin1Char('#')) && value.plays && !wwtools::object_name(*value.plays).empty()) {
            text += QStringLiteral(" · ") + object_title(*value.plays);
        }
        values->addItem(text, QVariant::fromValue<qlonglong>(value.id));
    }
    if (group.value) {
        int index = values->findData(QVariant::fromValue<qlonglong>(*group.value));
        if (index < 0) {
            values->addItem(id_text(*group.value), QVariant::fromValue<qlonglong>(*group.value));
            index = values->count() - 1;
        }
        values->setCurrentIndex(index);
    }
    const QString tip = group.set_by_event ? tx(Text::TransportSetByEvent)
                                           : tx(group.state ? Text::TransportGroupStateTip : Text::TransportGroupSwitchTip);
    row->setToolTip(tip);
    values->setToolTip(tip);
    values->setEnabled(!group.set_by_event);
    connect(values, &QComboBox::activated, this, [this, values, state = group.state, id = group.id](int index) {
        const QVariant data = values->itemData(index);
        choose_group(state, id, data.isValid() ? std::optional<std::int64_t>(data.toLongLong()) : std::nullopt);
    });
    layout->addWidget(label, 1);
    layout->addWidget(values, 1);
    return row;
}

// A game parameter: a slider over the range of its curves.
QWidget* Transport::parameter_row(const wwtools::ParameterUse& parameter) {
    constexpr int kSteps = 1000;
    const double min = parameter.min;
    const double max = parameter.max > parameter.min ? parameter.max : parameter.min + 100;
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(2, 1, 2, 1);
    layout->setSpacing(6);
    const QFont small = scaled_font(font(), 0.9);
    auto* label = new ElidedLabel(row);
    label->setFont(small);
    label->set_full_text(id_text(parameter.id));
    auto* slider = new QSlider(Qt::Horizontal, row);
    slider->setRange(0, kSteps);
    const auto position = [=](double value) {
        return static_cast<int>(std::lround(std::clamp((value - min) / (max - min), 0.0, 1.0) * kSteps));
    };
    const auto value_at = [=](int step) { return min + (max - min) * step / kSteps; };
    slider->setValue(position(parameter.value));
    auto* value = new QLabel(QString::number(parameter.value, 'g', 4), row);
    value->setFont(small);
    value->setObjectName(QStringLiteral("muted"));
    value->setMinimumWidth(value->fontMetrics().horizontalAdvance(QStringLiteral("-0000.0")));
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const QString tip = parameter.set_by_event
                            ? tx(Text::TransportSetByEvent)
                            : QStringLiteral("%1\n%2 … %3").arg(tx(Text::TransportParameterTip)).arg(min).arg(max);
    row->setToolTip(tip);
    slider->setToolTip(tip);
    slider->setEnabled(!parameter.set_by_event);
    connect(slider, &QSlider::valueChanged, this, [this, slider, value, value_at, id = parameter.id](int step) {
        const double x = value_at(step);
        value->setText(QString::number(x, 'g', 4));
        game_.parameters[id] = x;
        if (!slider->isSliderDown()) {
            repick_timer_->start();
        }
    });
    connect(slider, &QSlider::sliderReleased, repick_timer_, qOverload<>(&QTimer::start));
    slider->setMinimumWidth(40);
    layout->addWidget(label, 1);
    layout->addWidget(slider, 1);
    layout->addWidget(value);
    return row;
}

// How the sound was picked: a line for each container on the way, a switch
// with its values to choose.
void Transport::show_way() {
    plan_->clear();
    const bool shown = choice_ && choice_->start;
    plan_->setVisible(shown);
    if (!shown) {
        return;
    }
    const auto& pick = choice_->pick;
    for (const auto& group : pick.groups) {
        add_row(group_row(group));
    }
    // What the event sets for the game without playing by it.
    const auto set_groups = [&](const auto& values, bool state) {
        for (const auto& [id, value] : values) {
            if (std::ranges::none_of(pick.groups, [&](const auto& g) { return g.state == state && g.id == id; })) {
                add_row(group_row({state, id, value, true, {}}));
            }
        }
    };
    set_groups(pick.set.states, true);
    set_groups(pick.set.switches, false);
    for (const auto& parameter : pick.parameters) {
        add_row(parameter_row(parameter));
    }
    for (const auto& [id, value] : pick.set.parameters) {
        if (std::ranges::none_of(pick.parameters, [id](const auto& p) { return p.id == id; })) {
            add_row(parameter_row({id, value, value, value, true}));
        }
    }
    using Way = wwtools::PickStep::Way;
    for (const auto& step : choice_->pick.steps) {
        const QString title = object_title(*step.container);
        if (step.way != Way::Switch) {
            const Text text = step.way == Way::Random       ? Text::TransportStepRandom
                              : step.way == Way::Shuffle    ? Text::TransportStepShuffle
                              : step.way == Way::Sequence   ? Text::TransportStepSequence
                              : step.way == Way::Continuous ? Text::TransportStepContinuous
                              : step.way == Way::Together   ? Text::TransportStepTogether
                                                            : Text::TransportStepBlend;
            const bool counted = step.way == Way::Continuous || step.way == Way::Together || step.way == Way::Blend;
            auto* item = new QListWidgetItem(object_icon(*step.container),
                                             tx(text).arg(title).arg(counted ? step.index : step.index + 1).arg(step.count));
            item->setForeground(colors::muted());
            plan_->addItem(item);
            continue;
        }
        // The value is chosen in its group above; here what this container plays.
        QString value = step.index < step.values.size() ? value_name(*step.values[step.index]) : id_text(step.value);
        if (value.startsWith(QLatin1Char('#'))) {
            value = id_text(step.value);
        }
        if (step.index >= step.values.size()) {
            value = tx(Text::TransportSwitchPlaysNothing).arg(value);
        }
        auto* item = new QListWidgetItem(object_icon(*step.container), tx(Text::TransportSwitchValue).arg(title, value));
        item->setForeground(colors::muted());
        plan_->addItem(item);
    }
    auto voices = choice_->pick.voices;
    std::ranges::stable_sort(voices, {}, &wwtools::Voice::start);
    for (const auto& voice : voices) {
        QStringList parts{tx(Text::TransportVoice)
                              .arg(time_text(voice.start))
                              .arg(voice.media.source_id)
                              .arg(object_title(*voice.sound))};
        if (std::abs(voice.volume_db) >= 0.05) {
            parts << tx(Text::TransportVoiceVolume).arg(QString::number(voice.volume_db, 'f', 1));
        }
        if (std::abs(voice.pitch_cents) >= 0.5) {
            parts << tx(Text::TransportVoicePitch).arg(std::lround(voice.pitch_cents));
        }
        if (voice.infinite) {
            parts << tx(Text::TransportVoiceLoopsForever);
        } else if (voice.plays > 1) {
            parts << tx(Text::TransportVoiceLoops).arg(voice.plays);
        }
        if (voice.fade_in > 0) {
            parts << tx(Text::TransportVoiceFadeIn).arg(QString::number(voice.fade_in, 'f', 2));
        }
        const QString text = parts.join(QStringLiteral(" · "));
        auto* item = new QListWidgetItem(media_icon(), text);
        item->setToolTip(text);
        plan_->addItem(item);
    }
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

}  // namespace wwgui

#include "transport.moc"
