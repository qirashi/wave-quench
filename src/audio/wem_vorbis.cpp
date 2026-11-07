#include "audio/wem_vorbis.hpp"

#include "core/wem_info.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

namespace wwtools::audio {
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

void put_u8(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
}
void put_u16(std::vector<std::uint8_t>& out, std::uint32_t value) {
    put_u8(out, value);
    put_u8(out, value >> 8);
}
void put_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    put_u16(out, value);
    put_u16(out, value >> 16);
}
void put_tag(std::vector<std::uint8_t>& out, const char (&tag)[5]) {
    out.insert(out.end(), tag, tag + 4);
}

std::uint16_t checked_u16(std::size_t value, const char* what) {
    if (value > std::numeric_limits<std::uint16_t>::max()) {
        throw std::runtime_error(std::string(what) + " is too big for a Wwise Vorbis .wem");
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
            throw std::runtime_error("the sound is too long for a Wwise Vorbis .wem");
        }
        layout.starts.push_back(static_cast<std::uint32_t>(frame));
    }
    layout.decoded = layout.starts.empty() ? 0 : layout.starts.back();
    return layout;
}

std::vector<std::uint8_t> seek_table(std::uint32_t granularity, const Layout& layout,
                                     std::span<const WemVorbisPacket> packets, std::size_t setup_size) {
    std::vector<std::uint8_t> table;
    std::uint32_t last_frame = 0;
    std::size_t last_offset = 0;
    std::size_t offset = 2 + setup_size;  // from the start of the setup
    for (std::size_t i = 0; i < packets.size(); ++i) {
        if (layout.starts[i] - last_frame >= granularity) {
            put_u16(table, checked_u16(layout.starts[i] - last_frame, "a seek table step"));
            put_u16(table, checked_u16(offset - last_offset, "a seek table step"));
            last_frame = layout.starts[i];
            last_offset = offset;
        }
        offset += 2 + packets[i].bytes.size();
    }
    return table;
}

std::vector<std::uint8_t> fmt_chunk(const WemVorbisFormat& format, std::uint32_t frames, std::size_t data_size,
                                    std::size_t seek_size, std::size_t audio_offset, std::size_t max_packet,
                                    std::uint16_t granule_extra) {
    std::vector<std::uint8_t> fmt;
    fmt.reserve(kFmtSize);
    put_u16(fmt, kVorbisTag);
    put_u16(fmt, static_cast<std::uint32_t>(format.channels));
    put_u32(fmt, static_cast<std::uint32_t>(format.sample_rate));
    const auto bytes_per_second =
        frames > 0 ? static_cast<std::uint64_t>(data_size) * static_cast<std::uint64_t>(format.sample_rate) / frames : 0;
    put_u32(fmt, static_cast<std::uint32_t>(bytes_per_second));
    put_u16(fmt, 0);  // block align
    put_u16(fmt, 0);  // bits per sample
    put_u16(fmt, kFmtExtraSize);
    put_u16(fmt, 0);
    put_u32(fmt, format.channel_config);
    put_u32(fmt, frames);
    put_u32(fmt, static_cast<std::uint32_t>(audio_offset));  // loop start: the first packet
    put_u32(fmt, static_cast<std::uint32_t>(data_size));     // loop end: the end
    put_u16(fmt, 0);                                         // loop begin extra
    put_u16(fmt, granule_extra);                             // loop end extra
    put_u32(fmt, static_cast<std::uint32_t>(seek_size));
    put_u32(fmt, static_cast<std::uint32_t>(audio_offset));
    put_u16(fmt, checked_u16(max_packet, "a packet"));
    put_u16(fmt, granule_extra);
    put_u32(fmt, format.decode_alloc);
    put_u32(fmt, format.decode_alloc_x64);
    put_u32(fmt, format.setup_hash);
    put_u8(fmt, format.small_block);
    put_u8(fmt, format.large_block);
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
    const auto info = read_wem_info(wem);
    if (!info || info->big_endian) {
        throw std::runtime_error("not a .wem");
    }
    if (info->format_tag != kVorbisTag || info->fmt_size != kFmtSize) {
        throw std::runtime_error("only Wwise Vorbis .wem (of Wwise 2012 and later) can be encoded so far, this is " +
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
        throw std::runtime_error("the Wwise Vorbis header of the .wem isn't as expected");
    }
    return format;
}

std::vector<std::uint8_t> write_wem_vorbis(const WemVorbisFormat& format, std::span<const WemVorbisPacket> packets,
                                           std::uint32_t frames) {
    const Layout layout = layout_of(format, packets);
    if (layout.decoded < frames) {
        throw std::runtime_error("the Vorbis packets are shorter than the sound");
    }
    const auto granule_extra = checked_u16(layout.decoded - frames, "the end of the last block");

    std::vector<std::uint8_t> data;
    if (format.seek_granularity) {
        data = seek_table(*format.seek_granularity, layout, packets, format.setup.size());
    }
    const std::size_t seek_size = data.size();
    put_u16(data, checked_u16(format.setup.size(), "the setup"));
    data.insert(data.end(), format.setup.begin(), format.setup.end());
    const std::size_t audio_offset = data.size();
    std::size_t max_packet = 0;
    for (const auto& packet : packets) {
        put_u16(data, checked_u16(packet.bytes.size(), "a packet"));
        data.insert(data.end(), packet.bytes.begin(), packet.bytes.end());
        max_packet = std::max(max_packet, packet.bytes.size());
    }
    const auto fmt = fmt_chunk(format, frames, data.size(), seek_size, audio_offset, max_packet, granule_extra);

    // Wwise doesn't pad an odd "data": the RIFF ends with it.
    const std::size_t riff_size = 4 + 8 + fmt.size() + 8 + data.size();
    if (riff_size > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("the sound is too long for a .wem");
    }
    std::vector<std::uint8_t> wem;
    wem.reserve(8 + riff_size);
    put_tag(wem, "RIFF");
    put_u32(wem, static_cast<std::uint32_t>(riff_size));
    put_tag(wem, "WAVE");
    put_tag(wem, "fmt ");
    put_u32(wem, static_cast<std::uint32_t>(fmt.size()));
    wem.insert(wem.end(), fmt.begin(), fmt.end());
    put_tag(wem, "data");
    put_u32(wem, static_cast<std::uint32_t>(data.size()));
    wem.insert(wem.end(), data.begin(), data.end());
    return wem;
}

}  // namespace wwtools::audio
