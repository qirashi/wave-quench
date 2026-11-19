#include "audio/riff_markers.h"

#include "audio/bits.h"
#include "audio/riff.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace wq::audio {
namespace {

// A cue point: dwName, dwPosition, fccChunk, dwChunkStart, dwBlockStart,
// dwSampleOffset.
constexpr std::size_t kCuePointSize = 24;
constexpr std::size_t kCuePosition = 4;
constexpr std::size_t kCueSampleOffset = 20;
// A "labl" entry: the cue id, then the name ending with a zero.
constexpr std::size_t kLabelId = 4;

std::vector<PcmMarker> cue_points(std::span<const std::uint8_t> cue) {
    std::vector<PcmMarker> markers;
    if (cue.size() < 4) {
        return markers;
    }
    const std::size_t count = std::min<std::size_t>(u32_at(cue, 0), (cue.size() - 4) / kCuePointSize);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t point = 4 + i * kCuePointSize;
        const std::uint32_t offset = u32_at(cue, point + kCueSampleOffset);
        PcmMarker marker;
        marker.id = u32_at(cue, point);
        marker.frame = offset != 0 ? offset : u32_at(cue, point + kCuePosition);
        markers.push_back(std::move(marker));
    }
    return markers;
}

// The names of LIST "adtl" (there may be other LIST chunks, as "INFO").
void read_labels(std::span<const std::uint8_t> riff, std::vector<PcmMarker>& markers) {
    for (const auto& chunk : riff_chunks(riff)) {
        if (std::string_view(chunk.tag.data(), chunk.tag.size()) != "LIST" || !has_tag(chunk.payload, 0, "adtl")) {
            continue;
        }
        const auto list = chunk.payload;
        std::size_t offset = 4;
        while (offset + 8 <= list.size()) {
            const std::size_t size = u32_at(list, offset + 4);
            const std::size_t body = offset + 8;
            if (size > list.size() - body) {
                break;
            }
            if (has_tag(list, offset, "labl") && size >= kLabelId) {
                const std::uint32_t id = u32_at(list, body);
                const auto text = list.subspan(body + kLabelId, size - kLabelId);
                const auto end = std::ranges::find(text, std::uint8_t{0});
                for (auto& marker : markers) {
                    if (marker.id == id) {
                        marker.label.assign(text.begin(), end);
                    }
                }
            }
            offset = body + size + (size & 1);
        }
    }
}

std::vector<std::uint8_t> cue_payload(std::span<const PcmMarker> markers, CueStyle style) {
    std::vector<std::uint8_t> cue;
    ByteWriter out(cue);
    out.u32(static_cast<std::uint32_t>(markers.size()));
    for (const auto& marker : markers) {
        if (marker.frame < 0 || marker.frame > std::numeric_limits<std::uint32_t>::max()) {
            throw std::invalid_argument("a marker is outside what a \"cue \" chunk holds");
        }
        const auto frame = static_cast<std::uint32_t>(marker.frame);
        out.u32(marker.id);
        out.u32(frame);
        out.tag("data");
        out.u32(0);  // chunk start
        out.u32(0);  // block start
        out.u32(style == CueStyle::Wav ? frame : 0);
    }
    return cue;
}

std::vector<std::uint8_t> labels_payload(std::span<const PcmMarker> markers) {
    std::vector<std::uint8_t> list;
    ByteWriter out(list);
    out.tag("adtl");
    for (const auto& marker : markers) {
        if (marker.label.empty()) {
            continue;
        }
        std::vector<std::uint8_t> label;
        ByteWriter entry(label);
        entry.u32(marker.id);
        entry.raw({reinterpret_cast<const std::uint8_t*>(marker.label.data()), marker.label.size()});
        entry.u8(0);
        out.raw(chunk_bytes("labl", label));
    }
    return list;
}

}  // namespace

std::vector<PcmMarker> read_riff_markers(std::span<const std::uint8_t> riff) {
    const auto cue = riff_chunk(riff, "cue ");
    if (!cue) {
        return {};
    }
    auto markers = cue_points(*cue);
    read_labels(riff, markers);
    return markers;
}

std::vector<std::uint8_t> marker_chunks(std::span<const PcmMarker> markers, CueStyle style) {
    if (markers.empty()) {
        return {};
    }
    auto chunks = chunk_bytes("cue ", cue_payload(markers, style));
    if (std::ranges::any_of(markers, [](const PcmMarker& marker) { return !marker.label.empty(); })) {
        const auto list = chunk_bytes("LIST", labels_payload(markers));
        chunks.insert(chunks.end(), list.begin(), list.end());
    }
    return chunks;
}

}  // namespace wq::audio
