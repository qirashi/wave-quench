#include "audio/wem_chunks.h"

#include "audio/riff.h"
#include "audio/riff_loop.h"
#include "audio/riff_markers.h"

namespace wq::audio {

std::vector<std::uint8_t> wem_chunks(const WemChunks& chunks) {
    auto out = chunk_bytes("fmt ", chunks.fmt);
    if (chunks.loop) {
        const auto smpl = smpl_chunk(*chunks.loop, static_cast<std::uint32_t>(chunks.sample_rate));
        out.insert(out.end(), smpl.begin(), smpl.end());
    }
    if (!chunks.akd.empty()) {
        const auto akd = chunk_bytes("akd ", chunks.akd);
        out.insert(out.end(), akd.begin(), akd.end());
    }
    const auto markers =
        marker_chunks(markers_within({chunks.markers.begin(), chunks.markers.end()}, chunks.frames), CueStyle::Wem);
    out.insert(out.end(), markers.begin(), markers.end());
    return out;
}

}  // namespace wq::audio
