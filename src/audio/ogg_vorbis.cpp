#include "audio/ogg_vorbis.h"

#include "audio/ogg_stream.h"
#include "audio/vorbis_encoder.h"

#include <stdexcept>

namespace wq::audio {
namespace {

// One logical stream per file, so any serial number does.
constexpr int kSerialNumber = 0x77777777;

}  // namespace

std::vector<std::uint8_t> ogg_vorbis_file(const Pcm& pcm, float quality) {
    if (quality < -1.0f || quality > 10.0f) {
        throw std::invalid_argument("Ogg Vorbis quality is from -1 to 10");
    }
    VorbisEncoder encoder(pcm.channels, pcm.sample_rate, quality / 10.0f);
    OggStream stream(kSerialNumber);
    std::vector<std::uint8_t> file;

    // The headers alone on their pages, as the specification asks.
    auto headers = encoder.headers();
    for (std::size_t i = 0; i < headers.size(); ++i) {
        stream.add(headers[i], 0, i == 0, false);
    }
    stream.pages_to(file, true);

    auto packets = encoder.encode(pcm, true);
    for (std::size_t i = 0; i < packets.size(); ++i) {
        stream.add(packets[i].bytes, packets[i].granule, false, i + 1 == packets.size());
        stream.pages_to(file, false);
    }
    stream.pages_to(file, true);
    return file;
}

}  // namespace wq::audio
