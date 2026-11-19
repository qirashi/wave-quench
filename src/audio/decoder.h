#pragma once

#include "audio/pcm.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

// Decoding a .wem (or another format vgmstream knows: WAV, Ogg, and through
// FFmpeg FLAC, MP3, M4A, Opus...) from memory, with vgmstream. The decoder
// ignores loops: a sound plays once, from start to end.

namespace wq::audio {

struct StreamFormat {
    int channels = 0;
    int sample_rate = 0;
    std::int64_t samples = 0;  // per channel, to the end
    std::string codec;         // as vgmstream names it

    double seconds() const noexcept;
};

class Decoder {
public:
    // `name` tells vgmstream the format by its extension ("123.wem"). Throws
    // std::runtime_error if the data isn't recognised.
    Decoder(std::vector<std::uint8_t> data, std::string name);
    ~Decoder();
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    const StreamFormat& format() const noexcept { return format_; }

    // Interleaved float frames into `out` (its size is a multiple of the
    // channels). Returns the frames written: fewer than asked at the end.
    // Throws std::runtime_error if decoding fails.
    std::size_t read(std::span<float> out);
    bool done() const noexcept { return done_; }

    // Frame from the start; clamped to the length.
    void seek(std::int64_t frame);
    std::int64_t position() const noexcept { return position_; }

private:
    struct Library;
    std::unique_ptr<Library> library_;
    StreamFormat format_;
    std::int64_t position_ = 0;
    bool done_ = false;
};

// The whole sound from the start.
Pcm decode_all(Decoder& decoder);

// The whole sound of a file, with the loop of its "smpl" chunk and the
// markers of its "cue " (a WAV or a .wem). Throws std::runtime_error as the
// Decoder.
Pcm decode_sound(std::vector<std::uint8_t> file, std::string name);

// The whole sound as 16-bit PCM WAV, to listen to it elsewhere.
std::vector<std::uint8_t> decode_to_wav(Decoder& decoder);

}  // namespace wq::audio
