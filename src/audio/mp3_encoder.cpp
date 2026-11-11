#include "audio/mp3_encoder.h"

#include <lame.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>

namespace wq::audio {
namespace {

constexpr int kChunkFrames = 1152 * 32;
constexpr int kFlushBytes = 7200;  // what lame.h asks for the last frames

struct LameClose {
    void operator()(lame_global_flags* lame) const noexcept { lame_close(lame); }
};
using Lame = std::unique_ptr<lame_global_flags, LameClose>;

// lame.h: the worst case of one call is 1.25 × samples + 7200 bytes.
std::size_t buffer_size(int frames) {
    return static_cast<std::size_t>(frames) * 5 / 4 + kFlushBytes;
}

void check(int result, const char* what) {
    if (result < 0) {
        throw std::runtime_error(std::string("LAME: ") + what + " failed (" + std::to_string(result) + ")");
    }
}

Lame configured(const Pcm& pcm, const Mp3Settings& settings) {
    Lame lame(lame_init());
    if (!lame) {
        throw std::runtime_error("LAME: no memory for the encoder");
    }
    lame_global_flags* flags = lame.get();
    check(lame_set_num_channels(flags, pcm.channels), "the channels");
    check(lame_set_in_samplerate(flags, pcm.sample_rate), "the sample rate");
    check(lame_set_mode(flags, pcm.channels == 1 ? MONO : JOINT_STEREO), "the mode");
    if (settings.bitrate > 0) {
        check(lame_set_VBR(flags, vbr_off), "the constant bitrate");
        check(lame_set_brate(flags, settings.bitrate), "the bitrate");
    } else {
        check(lame_set_VBR(flags, vbr_default), "the variable bitrate");
        check(lame_set_VBR_quality(flags, static_cast<float>(settings.vbr)), "the VBR quality");
    }
    lame_set_write_id3tag_automatic(flags, 0);
    check(lame_set_bWriteVbrTag(flags, 1), "the LAME tag");
    check(lame_init_params(flags), "the settings");
    return lame;
}

// Frames `first`.. of the sound, at most kChunkFrames.
void encode_chunk(lame_global_flags* lame, const Pcm& pcm, std::size_t first, int frames,
                  std::vector<std::uint8_t>& out) {
    const float* samples = pcm.samples.data() + first * static_cast<std::size_t>(pcm.channels);
    std::vector<std::uint8_t> buffer(buffer_size(frames));
    const int size = static_cast<int>(buffer.size());
    // The interleaved call always steps by two samples, so mono goes as one channel.
    const int written = pcm.channels == 1
                            ? lame_encode_buffer_ieee_float(lame, samples, samples, frames, buffer.data(), size)
                            : lame_encode_buffer_interleaved_ieee_float(lame, samples, frames, buffer.data(), size);
    check(written, "encoding");
    out.insert(out.end(), buffer.begin(), buffer.begin() + written);
}

}  // namespace

std::vector<std::uint8_t> mp3_file(const Pcm& pcm, const Mp3Settings& settings) {
    if (pcm.channels != 1 && pcm.channels != 2) {
        throw std::invalid_argument("MP3 is mono or stereo: choose the channels");
    }
    if (settings.bitrate < 0 || settings.bitrate > 320 || settings.vbr < 0 || settings.vbr > 9) {
        throw std::invalid_argument("MP3: the bitrate is up to 320 kbps, the VBR quality from 0 to 9");
    }
    const Lame lame = configured(pcm, settings);
    std::vector<std::uint8_t> out;
    for (std::size_t first = 0; first < pcm.frames(); first += kChunkFrames) {
        const auto frames = static_cast<int>(std::min<std::size_t>(kChunkFrames, pcm.frames() - first));
        encode_chunk(lame.get(), pcm, first, frames, out);
    }
    std::vector<std::uint8_t> last(kFlushBytes);
    const int flushed = lame_encode_flush(lame.get(), last.data(), static_cast<int>(last.size()));
    check(flushed, "the last frames");
    out.insert(out.end(), last.begin(), last.begin() + flushed);

    // The LAME tag goes in place of the empty first frame LAME left for it.
    std::vector<std::uint8_t> tag(kFlushBytes);
    const std::size_t tag_size = lame_get_lametag_frame(lame.get(), tag.data(), tag.size());
    if (tag_size > 0 && tag_size <= out.size()) {
        std::copy_n(tag.begin(), tag_size, out.begin());
    }
    return out;
}

}  // namespace wq::audio
