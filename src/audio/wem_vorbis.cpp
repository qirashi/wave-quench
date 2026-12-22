#include "audio/wem_vorbis.h"

#include "audio/bits.h"
#include "audio/riff.h"
#include "audio/wem_chunks.h"

#include <wwiser/wem.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

namespace wq::audio {
namespace {

constexpr std::uint16_t kVorbisTag = 0xFFFF;
constexpr std::size_t kFmtSize = 0x42;
constexpr std::uint16_t kFmtExtraSize = 0x30;
constexpr std::uint32_t kMinGranularity = 1024;
constexpr std::uint32_t kMaxGranularity = 32768;

// Offsets in the "fmt " payload.
constexpr std::size_t kChannels = 0x02;
constexpr std::size_t kSampleRate = 0x04;
constexpr std::size_t kChannelConfig = 0x14;
constexpr std::size_t kSeekTableSize = 0x28;
constexpr std::size_t kDecodeAlloc = 0x34;
constexpr std::size_t kDecodeAllocX64 = 0x38;
constexpr std::size_t kSetupHash = 0x3C;
constexpr std::size_t kBlockSizes = 0x40;

class LittleEndian {
public:
    explicit LittleEndian(std::span<const std::uint8_t> data) : data_(data) {}

    std::uint32_t u32(std::size_t offset) const { return value(offset, 4); }
    std::uint16_t u16(std::size_t offset) const { return static_cast<std::uint16_t>(value(offset, 2)); }
    std::uint8_t u8(std::size_t offset) const { return static_cast<std::uint8_t>(value(offset, 1)); }
    std::span<const std::uint8_t> bytes(std::size_t offset, std::size_t size) const {
        check(offset, size);
        return data_.subspan(offset, size);
    }

private:
    void check(std::size_t offset, std::size_t size) const {
        if (offset > data_.size() || size > data_.size() - offset) {
            throw std::runtime_error("the .wem ends too early");
        }
    }
    std::uint32_t value(std::size_t offset, std::size_t size) const {
        check(offset, size);
        std::uint32_t result = 0;
        for (std::size_t i = size; i-- > 0;) {
            result = (result << 8) | data_[offset + i];
        }
        return result;
    }

    std::span<const std::uint8_t> data_;
};

std::uint16_t checked_u16(std::size_t value, const char* what) {
    if (value > std::numeric_limits<std::uint16_t>::max()) {
        throw std::runtime_error(std::string(what) + " is too big for a Vorbis .wem");
    }
    return static_cast<std::uint16_t>(value);
}

// The power of two the first entry was made with: it starts at least that far.
std::uint32_t granularity_of(std::uint16_t first_entry_frames) {
    std::uint32_t granularity = kMinGranularity;
    while (granularity * 2 <= kMaxGranularity && granularity * 2 <= first_entry_frames) {
        granularity *= 2;
    }
    return granularity;
}

// Where the packets start decoding, counted as Vorbis does: half of each of
// two neighbouring blocks overlap.
struct Layout {
    std::vector<std::uint32_t> starts;  // frame of each packet
    std::uint32_t decoded = 0;          // frames the blocks give
};

Layout layout_of(const WemVorbisFormat& format, std::span<const WemVorbisPacket> packets) {
    const auto block = [&](const WemVorbisPacket& packet) {
        return (1u << (packet.long_block ? format.large_block : format.small_block)) / 4;
    };
    Layout layout;
    std::uint64_t frame = 0;
    for (std::size_t i = 0; i < packets.size(); ++i) {
        if (i > 0) {
            frame += block(packets[i - 1]) + block(packets[i]);
        }
        if (frame > std::numeric_limits<std::uint32_t>::max()) {
            throw std::runtime_error("the sound is too long for a Vorbis .wem");
        }
        layout.starts.push_back(static_cast<std::uint32_t>(frame));
    }
    layout.decoded = layout.starts.empty() ? 0 : layout.starts.back();
    return layout;
}

std::optional<std::vector<std::uint8_t>> try_seek_table(std::uint32_t granularity, const Layout& layout,
                                                        std::span<const WemVorbisPacket> packets,
                                                        std::size_t setup_size) {
    constexpr std::uint32_t kMinPacketFrames = 0x80;
    constexpr std::uint32_t kMaxPacketFrames = 0x8000;
    constexpr std::size_t kMaxByteStep = std::numeric_limits<std::uint16_t>::max();
    std::vector<std::uint8_t> table;
    std::uint32_t last_frame = 0;
    std::size_t last_offset = 0;
    std::size_t offset = 2 + setup_size;  // from the start of the setup
    ByteWriter out(table);
    for (std::size_t i = 0; i < packets.size(); ++i) {
        const std::size_t next_offset = offset + 2 + packets[i].bytes.size();
        const std::uint32_t delta_frames = layout.starts[i] - last_frame;
        const bool byte_would_overflow =
            i > 0 && delta_frames >= kMinPacketFrames && (next_offset - last_offset) > kMaxByteStep;
        if (delta_frames >= granularity || byte_would_overflow) {
            const std::size_t delta_bytes = offset - last_offset;
            if (delta_frames > kMaxPacketFrames || delta_bytes > kMaxByteStep) {
                return std::nullopt;
            }
            out.u16(delta_frames);
            out.u16(static_cast<std::uint32_t>(delta_bytes));
            last_frame = layout.starts[i];
            last_offset = offset;
        }
        offset = next_offset;
    }
    return table;
}

std::vector<std::uint8_t> seek_table(std::uint32_t granularity, const Layout& layout,
                                     std::span<const WemVorbisPacket> packets, std::size_t setup_size) {
    std::uint32_t g = std::max(granularity, kMinGranularity);
    while (g >= kMinGranularity) {
        if (auto table = try_seek_table(g, layout, packets, setup_size)) {
            return *table;
        }
        if (g == kMinGranularity) {
            break;
        }
        g = std::max(g / 2, kMinGranularity);
    }
    return {};
}

// The loop of "fmt ": bytes from the start of the setup (after the seek
// table) and frames to skip after the start packet and before the end of
// the end packet.
struct PacketLoop {
    std::size_t start = 0;  // of the packet with its size
    std::size_t end = 0;    // after the packet
    std::uint16_t begin_extra = 0;
    std::uint16_t end_extra = 0;
};

// Decoding from a packet gives sound from its start in the layout on: the
// loop starts at the last packet up to its start and ends with the first
// one that reaches its end.
PacketLoop packet_loop(const Layout& layout, std::span<const WemVorbisPacket> packets, std::size_t setup_size,
                       const PcmLoop& loop) {
    const auto after_start = std::upper_bound(layout.starts.begin(), layout.starts.end(), loop.start);
    const auto end = std::lower_bound(layout.starts.begin(), layout.starts.end(), loop.end);
    if (after_start == layout.starts.begin() || end == layout.starts.end()) {
        throw std::runtime_error("the loop is outside the sound");
    }
    const auto start = after_start - 1;
    const auto start_index = static_cast<std::size_t>(start - layout.starts.begin());
    const auto end_index = static_cast<std::size_t>(end - layout.starts.begin());
    PacketLoop result;
    std::size_t offset = 2 + setup_size;
    for (std::size_t i = 0; i <= end_index; ++i) {
        if (i == start_index) {
            result.start = offset;
        }
        offset += 2 + packets[i].bytes.size();
    }
    result.end = offset;
    result.begin_extra = checked_u16(loop.start - *start, "the start of the loop packet");
    result.end_extra = checked_u16(*end - loop.end, "the end of the loop packet");
    return result;
}

// Without a loop the whole sound repeats: from the first packet to the end
// of the last, up to the frames.
PacketLoop whole_loop(std::span<const WemVorbisPacket> packets, std::size_t setup_size, std::uint16_t granule_extra) {
    PacketLoop result;
    result.start = 2 + setup_size;
    result.end = result.start;
    for (const auto& packet : packets) {
        result.end += 2 + packet.bytes.size();
    }
    result.end_extra = granule_extra;
    return result;
}

std::vector<std::uint8_t> fmt_chunk(const WemVorbisFormat& format, std::uint32_t frames, std::size_t data_size,
                                    std::size_t seek_size, std::size_t audio_offset, std::size_t max_packet,
                                    std::uint16_t granule_extra, const PacketLoop& loop) {
    std::vector<std::uint8_t> fmt;
    fmt.reserve(kFmtSize);
    ByteWriter out(fmt);
    out.u16(kVorbisTag);
    out.u16(static_cast<std::uint32_t>(format.channels));
    out.u32(static_cast<std::uint32_t>(format.sample_rate));
    const auto bytes_per_second =
        frames > 0 ? static_cast<std::uint64_t>(data_size) * static_cast<std::uint64_t>(format.sample_rate) / frames
                   : 0;
    out.u32(static_cast<std::uint32_t>(
        std::min<std::uint64_t>(bytes_per_second, std::numeric_limits<std::uint32_t>::max())));
    out.u16(0);  // block align
    out.u16(0);  // bits per sample
    out.u16(kFmtExtraSize);
    out.u16(0);
    out.u32(format.channel_config);
    out.u32(frames);
    out.u32(static_cast<std::uint32_t>(loop.start));
    out.u32(static_cast<std::uint32_t>(loop.end));
    out.u16(loop.begin_extra);
    out.u16(loop.end_extra);
    out.u32(static_cast<std::uint32_t>(seek_size));
    out.u32(static_cast<std::uint32_t>(audio_offset));
    out.u16(checked_u16(max_packet, "a packet"));
    out.u16(granule_extra);
    out.u32(format.decode_alloc);
    out.u32(format.decode_alloc_x64);
    out.u32(format.setup_hash);
    out.u8(format.small_block);
    out.u8(format.large_block);
    return fmt;
}

}  // namespace

std::uint32_t setup_hash(std::span<const std::uint8_t> setup) noexcept {
    std::uint32_t hash = 2166136261u;
    for (const std::uint8_t byte : setup) {
        hash = (hash * 16777619u) ^ byte;
    }
    return hash;
}

WemVorbisFormat read_wem_vorbis_format(std::span<const std::uint8_t> wem) {
    const auto info = wwiser::read_wem_info(wem);
    if (!info || info->big_endian) {
        throw std::runtime_error("not a .wem");
    }
    if (info->format_tag != kVorbisTag || info->fmt_size != kFmtSize) {
        throw std::runtime_error("only Vorbis .wem (of 2012 and later) can be encoded so far, this is " +
                                 std::string(info->codec()));
    }
    const LittleEndian bytes(wem);
    const std::size_t fmt = info->fmt_offset;
    WemVorbisFormat format;
    format.channels = bytes.u16(fmt + kChannels);
    format.sample_rate = static_cast<int>(bytes.u32(fmt + kSampleRate));
    format.channel_config = bytes.u32(fmt + kChannelConfig);
    format.decode_alloc = bytes.u32(fmt + kDecodeAlloc);
    format.decode_alloc_x64 = bytes.u32(fmt + kDecodeAllocX64);
    format.setup_hash = bytes.u32(fmt + kSetupHash);
    format.small_block = bytes.u8(fmt + kBlockSizes);
    format.large_block = bytes.u8(fmt + kBlockSizes + 1);

    // A prefetched start has the seek table and the setup too.
    const std::uint32_t seek_size = bytes.u32(fmt + kSeekTableSize);
    if (seek_size >= 4) {
        format.seek_granularity = granularity_of(bytes.u16(info->data_offset));
    }
    const std::size_t setup = info->data_offset + seek_size;
    const auto setup_bytes = bytes.bytes(setup + 2, bytes.u16(setup));
    format.setup.assign(setup_bytes.begin(), setup_bytes.end());
    if (format.channels <= 0 || format.sample_rate <= 0 || setup_hash(format.setup) != format.setup_hash) {
        throw std::runtime_error("the Vorbis header of the .wem isn't as expected");
    }
    return format;
}

std::vector<std::span<const std::uint8_t>> read_wem_vorbis_packets(std::span<const std::uint8_t> wem) {
    const WemVorbisFormat format = read_wem_vorbis_format(wem);
    const auto info = wwiser::read_wem_info(wem);
    const LittleEndian bytes(wem);
    const std::size_t end = std::min(info->data_offset + info->data_size, wem.size());
    std::size_t offset = info->data_offset + bytes.u32(info->fmt_offset + kSeekTableSize) + 2 + format.setup.size();
    std::vector<std::span<const std::uint8_t>> packets;
    while (offset + 2 <= end) {
        const std::size_t size = bytes.u16(offset);
        if (size > end - offset - 2) {
            break;  // cut off with the prefetched start
        }
        packets.push_back(wem.subspan(offset + 2, size));
        offset += 2 + size;
    }
    return packets;
}

std::vector<std::uint8_t> write_wem_vorbis(const WemVorbisFormat& format, std::span<const WemVorbisPacket> packets,
                                           std::uint32_t frames, std::optional<PcmLoop> loop,
                                           std::span<const PcmMarker> markers, std::span<const std::uint8_t> akd) {
    const Layout layout = layout_of(format, packets);
    if (layout.decoded < frames) {
        throw std::runtime_error("the Vorbis packets are shorter than the sound");
    }
    const auto granule_extra = checked_u16(layout.decoded - frames, "the end of the last block");
    if (loop && (loop->start < 0 || loop->end <= loop->start || loop->end > frames)) {
        throw std::invalid_argument("the loop is outside the sound");
    }
    const PacketLoop packets_loop = loop ? packet_loop(layout, packets, format.setup.size(), *loop)
                                         : whole_loop(packets, format.setup.size(), granule_extra);

    std::vector<std::uint8_t> data;
    if (format.seek_granularity) {
        data = seek_table(*format.seek_granularity, layout, packets, format.setup.size());
    }
    const std::size_t seek_size = data.size();
    ByteWriter out(data);
    out.u16(checked_u16(format.setup.size(), "the setup"));
    out.raw(format.setup);
    const std::size_t audio_offset = data.size();
    std::size_t max_packet = 0;
    for (const auto& packet : packets) {
        out.u16(checked_u16(packet.bytes.size(), "a packet"));
        out.raw(packet.bytes);
        max_packet = std::max(max_packet, packet.bytes.size());
    }
    const auto fmt =
        fmt_chunk(format, frames, data.size(), seek_size, audio_offset, max_packet, granule_extra, packets_loop);
    return riff_wave(wem_chunks({fmt, loop, markers, format.sample_rate, frames, akd}), data);
}

}  // namespace wq::audio
