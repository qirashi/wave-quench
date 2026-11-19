#include "audio/riff_loop.h"

#include "audio/bits.h"
#include "audio/riff.h"

#include <limits>
#include <stdexcept>

namespace wq::audio {
namespace {

// The "smpl" payload: the sampler fields, then the loops.
constexpr std::size_t kSmplLoopCount = 0x1C;
constexpr std::size_t kSmplLoops = 0x24;
constexpr std::size_t kSmplLoopSize = 0x18;
// In a loop.
constexpr std::size_t kLoopStart = 0x08;
constexpr std::size_t kLoopEnd = 0x0C;

}  // namespace

std::optional<PcmLoop> read_riff_loop(std::span<const std::uint8_t> riff) {
    const auto smpl = riff_chunk(riff, "smpl");
    if (!smpl || smpl->size() < kSmplLoops + kSmplLoopSize || u32_at(*smpl, kSmplLoopCount) == 0) {
        return std::nullopt;
    }
    const std::int64_t start = u32_at(*smpl, kSmplLoops + kLoopStart);
    const std::int64_t last = u32_at(*smpl, kSmplLoops + kLoopEnd);
    if (last < start) {
        return std::nullopt;
    }
    return PcmLoop{start, last + 1};
}

std::uint32_t wav_sample_period(int sample_rate) {
    constexpr std::int64_t kNanoseconds = 1'000'000'000;
    return sample_rate > 0 ? static_cast<std::uint32_t>((kNanoseconds + sample_rate / 2) / sample_rate) : 0;
}

std::vector<std::uint8_t> smpl_chunk(const PcmLoop& loop, std::uint32_t sample_period) {
    if (loop.start < 0 || loop.end <= loop.start || loop.end - 1 > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument("the loop doesn't fit a \"smpl\" chunk");
    }
    std::vector<std::uint8_t> chunk;
    ByteWriter out(chunk);
    out.tag("smpl");
    out.u32(static_cast<std::uint32_t>(kSmplLoops + kSmplLoopSize));
    out.u32(0);  // manufacturer
    out.u32(0);  // product
    out.u32(sample_period);
    out.u32(0);  // MIDI unity note
    out.u32(0);  // MIDI pitch fraction
    out.u32(0);  // SMPTE format
    out.u32(0);  // SMPTE offset
    out.u32(1);  // loops
    out.u32(0);  // sampler data
    out.u32(0);  // cue point id
    out.u32(0);  // forward
    out.u32(static_cast<std::uint32_t>(loop.start));
    out.u32(static_cast<std::uint32_t>(loop.end - 1));
    out.u32(0);  // fraction
    out.u32(0);  // play count: forever
    return chunk;
}

}  // namespace wq::audio
