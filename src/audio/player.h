#pragma once

#include "audio/sound_source.h"

#include <memory>

// Plays one sound on the default output device (miniaudio). The device runs
// its own thread and pulls the frames from the sound; the methods may be
// called from one other thread.

namespace wq::audio {

class Player {
public:
    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    // Plays from where the sound is; what was playing stops. Throws
    // std::runtime_error if the device can't be opened.
    void play(std::unique_ptr<SoundSource> sound);
    void stop();
    void set_paused(bool paused);
    void set_volume(float volume);  // 0..1

    // Goes on with this sound in place of the one loaded, from where that
    // one has got to (SoundSource::continue_from): with no gap and the pause
    // kept if the output format is the same; else as play(), paused if it was.
    void replace(std::unique_ptr<SoundSource> sound);

    bool loaded() const noexcept;    // a sound is loaded, finished or not
    bool paused() const noexcept;
    bool finished() const noexcept;  // played to the end
    const StreamFormat* format() const noexcept;

    // In frames.
    std::int64_t position() const;
    void seek(std::int64_t frame);

    // Peaks of the left and right channels (0..1, before the volume) since
    // the last call. Even channels count as left, odd as right.
    struct Peaks {
        float left = 0.0f;
        float right = 0.0f;
    };
    Peaks take_peaks() noexcept;

    // Copies the most recent mono samples (oldest to newest) from the output
    // ring buffer for live spectrum analysis. Returns false if unavailable.
    bool copy_recent_samples(std::span<float> out, int& sample_rate) const noexcept;

private:
    struct Device;
    void open_device(std::unique_ptr<SoundSource> sound, bool start_paused);
    std::unique_ptr<Device> device_;
    float volume_ = 1.0f;
};

}  // namespace wq::audio
