#pragma once

#include <ogg/ogg.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// One logical Ogg stream written with libogg: packets in, pages out.

namespace wq::audio {

class OggStream {
public:
    // Throws std::runtime_error if libogg can't start it.
    explicit OggStream(int serial);
    ~OggStream();
    OggStream(const OggStream&) = delete;
    OggStream& operator=(const OggStream&) = delete;

    // Throws std::runtime_error if the packet doesn't fit.
    void add(std::span<const std::uint8_t> bytes, std::int64_t granule, bool first, bool last);

    // Full pages, or with `flush` everything added so far, appended to `out`.
    // The offset in `out` of the last page appended.
    std::optional<std::size_t> pages_to(std::vector<std::uint8_t>& out, bool flush);

private:
    ogg_stream_state state_{};
    std::int64_t number_ = 0;
};

}  // namespace wq::audio
