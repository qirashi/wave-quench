#pragma once

#include "audio/player.h"
#include "core/event_pick.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// The sound playing in the window: one at a time. A view describes what can
// be played (Sound); the bytes are taken only when it starts.

namespace wwgui {

class Session;

class Playback final : public QObject {
    Q_OBJECT

public:
    struct Sound {
        QString key;   // the same key pauses and resumes instead of restarting
        QString name;  // "123.wem": vgmstream knows the format by it
        std::function<std::vector<std::uint8_t>()> bytes;
        std::optional<wwtools::LoopRegion> loop;  // seconds that repeat until stopped
    };

    explicit Playback(Session& session, QObject* parent = nullptr);
    ~Playback() override;

    // A .wem of the open files: its replacement if it has one, or the original.
    Sound media(std::int64_t id) const;
    std::optional<Sound> original_media(std::int64_t id) const;  // only for a replaced one

    // Starts the sound, or pauses and resumes it if it's the current one.
    void toggle(const Sound& sound);
    // Starts the sound at `seconds`. Errors go to the log.
    void play(const Sound& sound, double seconds = 0.0);
    void stop();
    void seek(double seconds);

    bool is_current(const QString& key) const { return player_.loaded() && key_ == key; }
    bool playing() const { return player_.loaded() && !player_.paused(); }
    bool finished() const { return player_.loaded() && player_.finished(); }  // played to the end
    double position() const;  // seconds
    double duration() const;

    // 0..100, kept in the settings. The gain grows with its square: the ear
    // hears loudness roughly that way.
    int volume() const noexcept { return volume_; }
    void set_volume(int percent);
    // Mutes, or brings back the volume before muting.
    void toggle_mute();

    // From the start again at the end. A sound with its own loop repeats it either way.
    bool loop() const noexcept { return loop_; }
    void set_loop(bool loop);

    // Peaks of the left and right channels since the last call, as heard.
    wwtools::audio::Player::Peaks take_peaks();

signals:
    void state_changed();  // started, paused, resumed or stopped
    void position_changed(double seconds);
    void volume_changed(int percent);

private:
    void tick();
    std::optional<wwtools::audio::Player::Loop> loop_frames(const wwtools::audio::StreamFormat& format) const;

    Session& session_;
    wwtools::audio::Player player_;
    QString key_;
    QTimer timer_;
    int volume_ = 0;
    int unmuted_volume_ = 0;
    bool loop_ = false;
    std::optional<wwtools::LoopRegion> sound_loop_;  // of the sound playing
};

}  // namespace wwgui
