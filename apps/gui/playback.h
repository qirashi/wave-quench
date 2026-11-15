#pragma once

#include "audio/player.h"
#include "core/event_pick.h"

#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

// The sound playing in the window: one at a time. A view describes what can
// be played (Sound); the bytes are taken only when it starts.

namespace wq::gui {

class Session;

class Playback final : public QObject {
    Q_OBJECT

public:
    struct Sound {
        QString key;   // the same key pauses and resumes instead of restarting
        QString name;  // "123.wem": vgmstream knows the format by it
        std::function<std::vector<std::uint8_t>()> bytes;
        std::optional<wq::LoopRegion> loop;  // seconds that repeat until stopped
        bool any_thread = false;             // bytes() reads no open file: a worker thread may call it
    };

    explicit Playback(Session& session, QObject* parent = nullptr);
    ~Playback() override;

    // A .wem of the open files: its replacement if it has one, or the original.
    Sound media(std::int64_t id) const;
    std::optional<Sound> original_media(std::int64_t id) const;  // only for a replaced one

    // Starts the sound at `seconds`. Errors go to the log.
    void play(const Sound& sound, double seconds = 0.0);
    // In place of the sound loaded, from `seconds`: with no gap and the pause
    // kept (another mix of an event, the original and its replacement). As
    // play() when nothing is loaded.
    void replace(const Sound& sound, double seconds);
    void stop();
    void set_paused(bool paused);  // of the sound loaded
    void seek(double seconds);

    bool is_current(const QString& key) const { return player_.loaded() && key_ == key; }
    bool active() const { return player_.loaded(); }  // playing or paused
    bool playing() const { return player_.loaded() && !player_.paused(); }
    bool paused() const { return player_.loaded() && player_.paused(); }
    bool finished() const { return player_.loaded() && player_.finished(); }  // played to the end
    double position() const;  // seconds
    double duration() const;

    // 0..100, kept in the settings. The gain grows with its square: the ear
    // hears loudness roughly that way.
    int volume() const noexcept { return volume_; }
    void set_volume(int percent);
    // Mutes, or brings back the volume before muting.
    void toggle_mute();

    // Peaks of the left and right channels since the last call, as heard.
    wq::audio::Player::Peaks take_peaks();

signals:
    void state_changed();  // started, paused, resumed or stopped
    void position_changed(double seconds);
    void volume_changed(int percent);

private:
    void tick();
    std::unique_ptr<wq::audio::Decoder> open(const Sound& sound, double seconds) const;
    std::optional<wq::audio::Player::Loop> loop_frames(const wq::audio::StreamFormat& format) const;

    Session& session_;
    wq::audio::Player player_;
    QString key_;
    QTimer timer_;
    int volume_ = 0;
    int unmuted_volume_ = 0;
    std::optional<wq::LoopRegion> sound_loop_;  // of the sound playing: repeats until stopped
};

}  // namespace wq::gui
