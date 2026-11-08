#include "core/blend.hpp"

namespace wwtools {
namespace {

BlendTrack read_track(const NodeView& layer) {
    const NodeView values = layer.object("LayerInitialValues");
    BlendTrack track;
    track.id = layer.integer_or("ulLayerID", 0);
    track.control_id = values.integer_or("rtpcID", 0);
    track.source = static_cast<RtpcSource>(values.integer_or("rtpcType", 0));
    track.rtpcs = read_rtpcs(values.object("InitialRTPC"));
    for (const NodeView& assoc : values.list("assocs").items()) {
        track.children.push_back({assoc.integer_or("ulAssociatedChildID", 0), read_curve(assoc)});
    }
    return track;
}

}  // namespace

std::vector<BlendTrack> read_blend_tracks(const NodeView& layer_container) {
    std::vector<BlendTrack> tracks;
    for (const NodeView& layer : layer_container.list("pLayers").items()) {
        tracks.push_back(read_track(layer));
    }
    return tracks;
}

}  // namespace wwtools
