#include "playback.h"

#include "application.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"

#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <stdexcept>

namespace wq::gui {
namespace {

constexpr int kTickMs = 40;
constexpr int kDefaultVolume = 70;
const QString kVolumeKey = QStringLiteral("audio/volume");

float gain(int percent) {
    const float level = static_cast<float>(percent) / 100.0f;
    return level * level;
}

// The change of a .wem, preferring one with its whole original: a bank may
// have kept only the start.
const wq::Change* media_change(const wq::Workspace& workspace, std::int64_t id) {
    const wq::Change* found = nullptr;
    for (const auto& change : workspace.changes()) {
        if (change.kind == wq::ChangeKind::Media && change.location.id == id) {
            if (!change.location.prefetch) {
                return &change;
            }
            found = found ? found : &change;
        }
    }
    return found;
}

}  // namespace

Playback::Playback(Session& session, QObject* parent) : QObject(parent), session_(session) {
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, &Playback::tick);
    connect(&watcher_, &QFutureWatcher<Opened>::finished, this, &Playback::opened);
    // The bytes being played may be gone or changed.
    connect(&session_, &Session::files_changed, this, &Playback::stop);
    connect(&session_, &Session::content_changed, this, &Playback::stop);

    volume_ = std::clamp(settings().value(kVolumeKey, kDefaultVolume).toInt(), 0, 100);
    unmuted_volume_ = volume_ > 0 ? volume_ : kDefaultVolume;
    player_.set_volume(gain(volume_));
}

void Playback::set_volume(int percent) {
    percent = std::clamp(percent, 0, 100);
    if (percent == volume_) {
        return;
    }
    volume_ = percent;
    if (percent > 0) {
        unmuted_volume_ = percent;
    }
    player_.set_volume(gain(percent));
    settings().setValue(kVolumeKey, percent);
    emit volume_changed(percent);
}

void Playback::toggle_mute() {
    set_volume(volume_ > 0 ? 0 : unmuted_volume_);
}

// A sound still being made reads no open file, but logs to the session.
Playback::~Playback() {
    watcher_.waitForFinished();
}

Playback::Sound Playback::media(std::int64_t id) const {
    const auto& workspace = session_.workspace();
    return {QStringLiteral("wem:%1").arg(id), QStringLiteral("%1.wem").arg(id), [&workspace, id] {
                if (const auto* change = media_change(workspace, id)) {
                    return change->replacement.get();
                }
                const auto copy = workspace.preferred_copy(id);
                if (!copy) {
                    throw std::runtime_error("the .wem isn't in the open files");
                }
                return workspace.media_bytes(*copy);
            }};
}

std::optional<Playback::Sound> Playback::original_media(std::int64_t id) const {
    const auto& workspace = session_.workspace();
    if (!media_change(workspace, id)) {
        return std::nullopt;
    }
    return Sound{QStringLiteral("wem:%1:original").arg(id), QStringLiteral("%1.wem").arg(id), [&workspace, id] {
                     const auto* change = media_change(workspace, id);
                     if (!change) {
                         throw std::runtime_error("the .wem has no replacement any more");
                     }
                     return change->original.get();
                 }};
}

void Playback::set_paused(bool paused) {
    if (!player_.loaded() || player_.paused() == paused) {
        return;
    }
    try {
        player_.set_paused(paused);
    } catch (const std::exception& e) {
        session_.log(wwiser::LogLevel::Error, tx(Text::PlaybackSound).arg(qs(e.what())));
        stop();
        return;
    }
    if (player_.paused()) {
        timer_.stop();
    } else {
        timer_.start();
    }
    emit state_changed();
}

Playback::Opened Playback::open(const Sound& sound) {
    try {
        return {std::make_unique<wq::audio::Decoder>(sound.bytes(), sound.name.toStdString()), sound.name, {}};
    } catch (const std::exception& e) {
        return {nullptr, sound.name, qs(e.what())};
    }
}

void Playback::play(const Sound& sound, double seconds) {
    stop();
    start_at_ = seconds;
    load(sound);
}

void Playback::replace(const Sound& sound) {
    if (!active()) {
        play(sound);
        return;
    }
    load(sound);
}

// Opens the sound and lets it take over; one made on a worker thread does
// when it is ready.
void Playback::load(const Sound& sound) {
    key_ = sound.key;
    next_loop_ = sound.loop;
    if (!sound.any_thread) {
        loading_ = false;  // a sound still being made is dropped
        take(open(sound));
        return;
    }
    loading_ = true;
    load_clock_.start();
    watcher_.setFuture(QtConcurrent::run([sound] { return open(sound); }));
    emit state_changed();
}

void Playback::opened() {
    if (!loading_) {
        return;  // dropped meanwhile
    }
    loading_ = false;
    load_seconds_ = static_cast<double>(load_clock_.elapsed()) / 1000.0;
    take(watcher_.future().takeResult());
}

// The sound plays: in place of the one loaded, from where that one has got
// to, or else from the start asked for.
void Playback::take(Opened opened) {
    if (!opened.decoder) {
        fail(opened.name, opened.error);
        return;
    }
    auto& decoder = opened.decoder;
    try {
        const bool replacing = player_.loaded();
        const auto& format = decoder->format();
        const double seconds = replacing ? std::min(position(), format.seconds()) : start_at_;
        if (seconds > 0.0) {
            decoder->seek(static_cast<std::int64_t>(seconds * format.sample_rate));
        }
        sound_loop_ = next_loop_;
        const auto loop = loop_frames(decoder->format());
        if (replacing) {
            player_.replace(std::move(decoder), loop);
        } else {
            player_.set_loop(loop);
            player_.play(std::move(decoder));
            timer_.start();
        }
    } catch (const std::exception& e) {
        fail(opened.name, qs(e.what()));
        return;
    }
    emit state_changed();
    emit position_changed(position());
}

void Playback::fail(const QString& name, const QString& error) {
    session_.log(wwiser::LogLevel::Error, tx(Text::PlaybackCouldntPlay).arg(name, error));
    stop();
}

void Playback::stop() {
    const bool was_active = active();
    loading_ = false;
    key_.clear();
    if (!was_active) {
        return;
    }
    timer_.stop();
    player_.stop();
    emit state_changed();
    emit position_changed(0.0);
}

void Playback::seek(double seconds) {
    if (const auto* format = player_.format()) {
        player_.seek(static_cast<std::int64_t>(std::max(seconds, 0.0) * format->sample_rate));
        emit position_changed(position());
    }
}

double Playback::position() const {
    const auto* format = player_.format();
    return format ? static_cast<double>(player_.position()) / format->sample_rate : 0.0;
}

double Playback::duration() const {
    const auto* format = player_.format();
    return format ? format->seconds() : 0.0;
}

// The loop of the sound, if it has one.
std::optional<wq::audio::Player::Loop> Playback::loop_frames(const wq::audio::StreamFormat& format) const {
    const auto frame = [&format](double seconds) {
        return std::clamp(static_cast<std::int64_t>(seconds * format.sample_rate), std::int64_t{0}, format.samples);
    };
    if (sound_loop_) {
        return wq::audio::Player::Loop{frame(sound_loop_->start), frame(sound_loop_->end)};
    }
    return std::nullopt;
}

wq::audio::Player::Peaks Playback::take_peaks() {
    auto peaks = player_.take_peaks();
    const float level = gain(volume_);
    return {peaks.left * level, peaks.right * level};
}

void Playback::tick() {
    if (player_.finished()) {
        stop();
        return;
    }
    emit position_changed(position());
}

}  // namespace wq::gui
