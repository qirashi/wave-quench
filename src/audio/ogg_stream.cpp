#include "audio/ogg_stream.h"

#include <stdexcept>

namespace wq::audio {

OggStream::OggStream(int serial) {
    if (ogg_stream_init(&state_, serial) != 0) {
        throw std::runtime_error("libogg: the stream doesn't start");
    }
}

OggStream::~OggStream() {
    ogg_stream_clear(&state_);
}

void OggStream::add(std::span<const std::uint8_t> bytes, std::int64_t granule, bool first, bool last) {
    ogg_packet packet{};
    // libogg copies the bytes and doesn't change them.
    packet.packet = const_cast<std::uint8_t*>(bytes.data());
    packet.bytes = static_cast<long>(bytes.size());
    packet.b_o_s = first ? 1 : 0;
    packet.e_o_s = last ? 1 : 0;
    packet.granulepos = granule;
    packet.packetno = number_++;
    if (ogg_stream_packetin(&state_, &packet) != 0) {
        throw std::runtime_error("libogg: a packet doesn't fit the stream");
    }
}

std::optional<std::size_t> OggStream::pages_to(std::vector<std::uint8_t>& out, bool flush) {
    std::optional<std::size_t> last;
    ogg_page page{};
    while ((flush ? ogg_stream_flush(&state_, &page) : ogg_stream_pageout(&state_, &page)) != 0) {
        last = out.size();
        out.insert(out.end(), page.header, page.header + page.header_len);
        out.insert(out.end(), page.body, page.body + page.body_len);
    }
    return last;
}

}  // namespace wq::audio
