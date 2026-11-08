#include "audio/ogg_vorbis.hpp"

#include "audio/vorbis_encoder.hpp"

#include <ogg/ogg.h>

#include <stdexcept>

namespace wwtools::audio {
namespace {

// One logical stream per file, so any serial number does.
constexpr int kSerialNumber = 0x77777777;

class OggStream {
public:
    OggStream() {
        if (ogg_stream_init(&state_, kSerialNumber) != 0) {
            throw std::runtime_error("libogg: the stream doesn't start");
        }
    }
    ~OggStream() { ogg_stream_clear(&state_); }
    OggStream(const OggStream&) = delete;
    OggStream& operator=(const OggStream&) = delete;

    void add(std::vector<std::uint8_t>& bytes, std::int64_t granule, bool first, bool last) {
        ogg_packet packet{};
        packet.packet = bytes.data();
        packet.bytes = static_cast<long>(bytes.size());
        packet.b_o_s = first ? 1 : 0;
        packet.e_o_s = last ? 1 : 0;
        packet.granulepos = granule;
        packet.packetno = number_++;
        if (ogg_stream_packetin(&state_, &packet) != 0) {
            throw std::runtime_error("libogg: a packet doesn't fit the stream");
        }
    }

    // Full pages, or with `flush` everything added so far.
    void pages_to(std::vector<std::uint8_t>& out, bool flush) {
        ogg_page page{};
        while ((flush ? ogg_stream_flush(&state_, &page) : ogg_stream_pageout(&state_, &page)) != 0) {
            out.insert(out.end(), page.header, page.header + page.header_len);
            out.insert(out.end(), page.body, page.body + page.body_len);
        }
    }

private:
    ogg_stream_state state_{};
    std::int64_t number_ = 0;
};

}  // namespace

std::vector<std::uint8_t> ogg_vorbis_file(const Pcm& pcm, float quality) {
    if (quality < -1.0f || quality > 10.0f) {
        throw std::invalid_argument("Ogg Vorbis quality is from -1 to 10");
    }
    VorbisEncoder encoder(pcm.channels, pcm.sample_rate, quality / 10.0f);
    OggStream stream;
    std::vector<std::uint8_t> file;

    // The headers alone on their pages, as the specification asks.
    auto headers = encoder.headers();
    for (std::size_t i = 0; i < headers.size(); ++i) {
        stream.add(headers[i], 0, i == 0, false);
    }
    stream.pages_to(file, true);

    auto packets = encoder.encode(pcm);
    for (std::size_t i = 0; i < packets.size(); ++i) {
        stream.add(packets[i].bytes, packets[i].granule, false, i + 1 == packets.size());
        stream.pages_to(file, false);
    }
    stream.pages_to(file, true);
    return file;
}

}  // namespace wwtools::audio
