#pragma once

#include "audio/decoder.h"

#include <cstdint>
#include <memory>
#include <optional>

// Plays one decoded sound on the default output device (miniaudio). The
// device runs its own thread and pulls the frames from the decoder; the
// methods may be called from one other thread.

namespace wq::audio {

class Player {
public:
    Player();
    ~Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;

    // Plays from the start; what was playing stops. Throws std::runtime_error
    // if the device can't be opened.
    void play(std::unique_ptr<Decoder> decoder);
    void stop();
    void set_paused(bool paused);
    void set_volume(float volume);  // 0..1

    // Frames [start, end) that play again and again, with no gap; none: the
    // sound plays to its end once. Kept for the next sounds too.
    struct Loop {
        std::int64_t start = 0;
        std::int64_t end = 0;
    };
    void set_loop(std::optional<Loop> loop);
    // Goes on with this sound in place of the one loaded, with no gap and
    // the pause kept, if the output format is the same; else as play(),
    // paused if it was. With its own loop, as set_loop.
    void replace(std::unique_ptr<Decoder> decoder, std::optional<Loop> loop);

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

private:
    struct Device;
    std::unique_ptr<Device> device_;
    float volume_ = 1.0f;
    std::optional<Loop> loop_;
};

}  // namespace wq::audio
