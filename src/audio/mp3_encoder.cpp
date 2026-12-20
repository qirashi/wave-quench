#include "audio/mp3_encoder.h"

#include <lame.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <shared_mutex>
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

// LAME writes global lookup tables during lame_init_params(), so init is
// exclusive while encoding itself runs concurrently under a shared lock.
std::shared_mutex& lame_tables_mutex() {
    static std::shared_mutex mutex;
    return mutex;
}

// lame.h: the worst case of one call is 1.25 × output samples + 7200 bytes.
// Low input rates (< 8 kHz) may be upsampled by LAME.
std::size_t buffer_size(int in_frames, int in_rate, int out_rate) {
    const std::int64_t scaled = out_rate > in_rate && in_rate > 0
                                    ? (std::int64_t{in_frames} * out_rate + in_rate - 1) / in_rate
                                    : std::int64_t{in_frames};
    return static_cast<std::size_t>(scaled) * 5 / 4 + kFlushBytes;
}

void check(int result, const char* what) {
    if (result < 0) {
        throw std::runtime_error(std::string("LAME: ") + what + " failed (" + std::to_string(result) + ")");
    }
}

Lame configured(const Pcm& pcm, const Mp3Settings& settings) {
    const std::unique_lock lock(lame_tables_mutex());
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
void encode_chunk(lame_global_flags* lame, const Pcm& pcm, std::size_t first, int frames, int out_rate,
                  std::vector<std::uint8_t>& out) {
    const float* samples = pcm.samples.data() + first * static_cast<std::size_t>(pcm.channels);
    std::vector<std::uint8_t> buffer(buffer_size(frames, pcm.sample_rate, out_rate));
    const int size = static_cast<int>(buffer.size());
    const std::shared_lock lock(lame_tables_mutex());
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
    if (pcm.sample_rate <= 0) {
        throw std::invalid_argument("MP3: the sample rate must be positive");
    }
    if (settings.bitrate < 0 || settings.bitrate > 320 || settings.vbr < 0 || settings.vbr > 9) {
        throw std::invalid_argument("MP3: the bitrate is up to 320 kbps, the VBR quality from 0 to 9");
    }
    const Lame lame = configured(pcm, settings);
    const int out_rate = std::max(lame_get_out_samplerate(lame.get()), pcm.sample_rate);
    const int chunk_frames =
        out_rate > pcm.sample_rate
            ? std::max(1, static_cast<int>(std::int64_t{kChunkFrames} * pcm.sample_rate / out_rate))
            : kChunkFrames;
    std::vector<std::uint8_t> out;
    for (std::size_t first = 0; first < pcm.frames(); first += static_cast<std::size_t>(chunk_frames)) {
        const auto frames =
            static_cast<int>(std::min<std::size_t>(static_cast<std::size_t>(chunk_frames), pcm.frames() - first));
        encode_chunk(lame.get(), pcm, first, frames, out_rate, out);
    }
    std::vector<std::uint8_t> last(kFlushBytes);
    int flushed = 0;
    {
        const std::shared_lock lock(lame_tables_mutex());
        flushed = lame_encode_flush(lame.get(), last.data(), static_cast<int>(last.size()));
    }
    check(flushed, "the last frames");
    out.insert(out.end(), last.begin(), last.begin() + flushed);

    // The LAME tag goes in place of the empty first frame LAME left for it.
    std::vector<std::uint8_t> tag(kFlushBytes);
    std::size_t tag_size = lame_get_lametag_frame(lame.get(), tag.data(), tag.size());
    if (tag_size > tag.size()) {
        tag.resize(tag_size);
        tag_size = lame_get_lametag_frame(lame.get(), tag.data(), tag.size());
    }
    if (tag_size > 0 && tag_size <= tag.size() && tag_size <= out.size()) {
        std::copy_n(tag.begin(), tag_size, out.begin());
    }
    return out;
}

}  // namespace wq::audio
