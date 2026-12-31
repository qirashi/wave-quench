#pragma once

#include "audio/player.h"
#include "audio/spectrum.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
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
        // A mix in place of bytes. A stop token requests a complete mix for the waveform.
        std::function<std::unique_ptr<wq::audio::SoundSource>(std::optional<std::stop_token>)> make;
        bool any_thread = false;  // bytes() or make() reads no open file: a worker thread may call it
    };

    explicit Playback(Session& session, QObject* parent = nullptr);
    ~Playback() override;

    // A .wem of the open files: its replacement if it has one, or the original.
    Sound media(std::int64_t id) const;
    std::optional<Sound> original_media(std::int64_t id) const;  // only for a replaced one

    // Starts the sound at `seconds`. Errors go to the log. A sound made on a
    // worker thread (any_thread) starts when it is ready; it is current
    // meanwhile, and a play, replace or stop before then drops it.
    void play(const Sound& sound, double seconds = 0.0);
    // In place of the sound loaded, from where that one has got to by then:
    // with no gap and the pause kept (another mix of an event, the original
    // and its replacement); the voices of a mix go on in the new one. The one
    // loaded plays on until this one is ready. As play() when nothing is loaded.
    void replace(const Sound& sound);
    void stop();
    void set_paused(bool paused);  // of the sound loaded
    void seek(double seconds);

    bool is_current(const QString& key) const { return active() && key_ == key; }
    bool active() const { return player_.loaded() || loading_; }  // playing, paused or being made
    bool loading() const noexcept { return loading_; }            // a sound is being made on a worker thread
    // Seconds the last sound made on a worker thread in place of another
    // took to be ready: what the next one is expected to take.
    double load_seconds() const noexcept { return load_seconds_; }
    bool playing() const { return player_.loaded() && !player_.paused(); }
    bool paused() const { return player_.loaded() && player_.paused(); }
    bool finished() const { return player_.loaded() && player_.finished(); }  // played to the end
    double position() const;                                                  // seconds
    double duration() const;

    // 0..100, kept in the settings. The gain grows with its square: the ear
    // hears loudness roughly that way.
    int volume() const noexcept { return volume_; }
    void set_volume(int percent);
    // Mutes, or brings back the volume before muting.
    void toggle_mute();

    // Peaks of the left and right channels since the last call, as heard.
    wq::audio::Player::Peaks take_peaks();

    // Frequency spectrum of the currently playing output audio.
    std::optional<std::array<float, wq::audio::kSpectrumBands>> take_spectrum() const;

signals:
    void state_changed();  // started, paused, resumed or stopped
    void position_changed(double seconds);
    void volume_changed(int percent);

private:
    // A sound opened on a worker thread, or why it couldn't be.
    struct Opened {
        std::unique_ptr<wq::audio::SoundSource> sound;
        QString name;
        QString error;
    };

    void tick();
    static Opened open(const Sound& sound);
    void load(const Sound& sound);
    void opened();
    void take(Opened opened);
    void fail(const QString& name, const QString& error);

    Session& session_;
    wq::audio::Player player_;
    QString key_;  // of the sound loaded, or of the one being made to take its place
    QTimer timer_;
    int volume_ = 0;
    int unmuted_volume_ = 0;
    double start_at_ = 0.0;  // where it starts when nothing plays
    bool loading_ = false;
    bool replacing_ = false;  // the sound being made takes the place of one loaded
    QElapsedTimer load_clock_;
    double load_seconds_ = 0.0;
    QFutureWatcher<Opened> watcher_;
};

}  // namespace wq::gui
