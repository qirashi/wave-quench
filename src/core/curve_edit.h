#pragma once

#include "core/field_path.h"

#include <wwiser/node.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

// Points of a curve (core/rtpc.h) added and removed, and the sounds a track
// of a blend container plays (core/blend.h). A curve is found by the field
// that counts its points (Curve::count), by names, so a mod project finds it
// in another version of the bank. As in variants.h, each edit gives the bank
// parsed again with it, and throws wwiser::Error if the result doesn't parse
// as cleanly as the bank.

namespace wq {

// A point at `x` with the stored Y `stored_y` (curve_stored), before point
// `index` (after the last one if past them), in the shape of the point
// before it: the segment it splits keeps its look. Linear at the start.
std::unique_ptr<wwiser::Root> with_curve_point(const wwiser::Root& bank, const FieldPath& count, std::size_t index,
                                               double x, double stored_y);

// Point `index` of the curve removed. Throws wwiser::Error if it has no such point.
std::unique_ptr<wwiser::Root> without_curve_point(const wwiser::Root& bank, const FieldPath& count, std::size_t index);

// A child of a track as a bank has it: its bytes, with its crossfade curve,
// and its place among the children of the track.
struct TrackChild {
    std::vector<std::uint8_t> bytes;
    std::size_t position = 0;
};

// nullopt if the track doesn't play `child` or the bank has no such track.
std::optional<TrackChild> track_child(const wwiser::Root& bank, std::int64_t container, std::size_t track,
                                      std::int64_t child);

// The blend container `container` with its child `child` played by track
// `track` too. As `earlier` had it (taken from an earlier version of the
// bank), else at full volume, by a crossfade curve of two points over the X
// of the other curves of the track (0 to 100 without them), after them.
// Throws wwiser::Error if `child` isn't a child of the container or the
// track plays it already.
std::unique_ptr<wwiser::Root> with_track_child(const wwiser::Root& bank, std::int64_t container, std::size_t track,
                                               std::int64_t child, const TrackChild* earlier = nullptr);

// `child` no more played by track `track`. Throws wwiser::Error if the track doesn't play it.
std::unique_ptr<wwiser::Root> without_track_child(const wwiser::Root& bank, std::int64_t container, std::size_t track,
                                                  std::int64_t child);

}  // namespace wq
