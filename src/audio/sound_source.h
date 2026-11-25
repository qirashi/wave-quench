#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

// A sound the player pulls frames from: a decoded file or a mix made while
// it plays.

namespace wq::audio {

struct StreamFormat {
    int channels = 0;
    int sample_rate = 0;
    std::int64_t samples = 0;  // per channel, to the end
    std::string codec;         // as vgmstream names it

    double seconds() const noexcept;
};

class SoundSource {
public:
    virtual ~SoundSource() = default;

    virtual const StreamFormat& format() const noexcept = 0;

    // Interleaved float frames into `out` (its size is a multiple of the
    // channels). Returns the frames written: fewer than asked at the end.
    // Throws std::runtime_error if the sound can't be made.
    virtual std::size_t read(std::span<float> out) = 0;
    virtual bool done() const noexcept = 0;

    // Frame from the start; clamped to the length.
    virtual void seek(std::int64_t frame) = 0;
    virtual std::int64_t position() const noexcept = 0;

    // Takes the place of `playing` (of the same format) with no gap: goes
    // on from where it has got to.
    virtual void continue_from(const SoundSource& playing) { seek(playing.position()); }

protected:
    SoundSource() = default;
    SoundSource(const SoundSource&) = default;
    SoundSource& operator=(const SoundSource&) = default;
};

}  // namespace wq::audio
