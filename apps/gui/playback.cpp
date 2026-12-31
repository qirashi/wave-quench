#include "playback.h"

#include "application.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"

#include "audio/decoder.h"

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

QString location_key(const wq::MediaLocation& loc) {
    return QStringLiteral("%1:%2:%3:%4")
        .arg(static_cast<int>(loc.file.kind))
        .arg(loc.file.index)
        .arg(loc.id)
        .arg(loc.language);
}

// The change matching a specific copy of a .wem. `latest` picks the newest
// replacement; otherwise the earliest recorded change holds the pre-edit original.
const wq::Change* copy_change(const wq::Workspace& workspace, const wq::MediaLocation& copy, bool latest) {
    const auto matches = [&](const wq::Change& change) {
        return change.kind == wq::ChangeKind::Media && change.location.file == copy.file &&
               change.location.id == copy.id && change.location.language == copy.language;
    };
    const auto& changes = workspace.changes();
    if (latest) {
        for (std::size_t i = changes.size(); i-- > 0;) {
            if (matches(changes[i])) {
                return &changes[i];
            }
        }
    } else {
        for (const auto& change : changes) {
            if (matches(change)) {
                return &change;
            }
        }
    }
    return nullptr;
}

}  // namespace

Playback::Playback(Session& session, QObject* parent) : QObject(parent), session_(session) {
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, &Playback::tick);
    connect(&watcher_, &QFutureWatcher<Opened>::finished, this, &Playback::opened);
    // An edit or other files: the transport stops the sound or plays it on
    // in its new mix (Transport::rebuild, content_changed).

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
    player_.stop();
}

Playback::Sound Playback::media(std::int64_t id) const {
    const auto& workspace = session_.workspace();
    const auto copy = workspace.preferred_copy(id);
    const QString key = copy ? QStringLiteral("wem:%1").arg(location_key(*copy)) : QStringLiteral("wem:%1").arg(id);
    return {key, QStringLiteral("%1.wem").arg(id), [&workspace, id, copy] {
                const auto active = copy ? copy : workspace.preferred_copy(id);
                if (!active) {
                    throw std::runtime_error("the .wem isn't in the open files");
                }
                if (const auto* change = copy_change(workspace, *active, true)) {
                    return change->replacement.get();
                }
                return workspace.media_bytes(*active);
            }};
}

std::optional<Playback::Sound> Playback::original_media(std::int64_t id) const {
    const auto& workspace = session_.workspace();
    const auto copy = workspace.preferred_copy(id);
    if (!copy || !copy_change(workspace, *copy, false)) {
        return std::nullopt;
    }
    return Sound{QStringLiteral("wem:%1:original").arg(location_key(*copy)), QStringLiteral("%1.wem").arg(id),
                 [&workspace, target = *copy] {
                     const auto* change = copy_change(workspace, target, false);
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
        if (sound.make) {
            return {sound.make(std::nullopt), sound.name, {}};
        }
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
    replacing_ = player_.loaded();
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
    if (replacing_) {
        load_seconds_ = static_cast<double>(load_clock_.elapsed()) / 1000.0;
    }
    take(watcher_.future().takeResult());
}

// The sound plays: in place of the one loaded, from where that one has got
// to, or else from the start asked for.
void Playback::take(Opened opened) {
    if (!opened.sound) {
        fail(opened.name, opened.error);
        return;
    }
    auto& sound = opened.sound;
    try {
        if (player_.loaded()) {
            player_.replace(std::move(sound));
        } else {
            if (start_at_ > 0.0) {
                sound->seek(static_cast<std::int64_t>(start_at_ * sound->format().sample_rate));
            }
            player_.play(std::move(sound));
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

wq::audio::Player::Peaks Playback::take_peaks() {
    auto peaks = player_.take_peaks();
    const float level = gain(volume_);
    return {peaks.left * level, peaks.right * level};
}

std::optional<std::array<float, wq::audio::kSpectrumBands>> Playback::take_spectrum() const {
    if (!playing()) {
        return std::nullopt;
    }
    std::array<float, wq::audio::kSpectrumFftSize> samples{};
    int sample_rate = 0;
    if (!player_.copy_recent_samples(samples, sample_rate)) {
        return std::nullopt;
    }
    return wq::audio::compute_spectrum(samples, sample_rate);
}

void Playback::tick() {
    if (player_.finished()) {
        stop();
        return;
    }
    emit position_changed(position());
}

}  // namespace wq::gui
