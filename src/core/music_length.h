#pragma once

#include <wwiser/node.h>
#include <wwiser/value.h>

#include <cstdint>
#include <span>
#include <vector>

// Music tracks keep the length of their sources in the bank: a clip has
// fSrcDuration and its trims, a segment its fDuration and cues. A .wem of
// another length needs them changed, or the music is cut or a gap of
// silence follows it.

namespace wwtools {

struct FieldEdit {
    const wwiser::Field* field = nullptr;
    wwiser::FieldValue value;
};

// The edits for the clips that play `id` with `duration_ms` as the new
// length of the source:
// - fSrcDuration is the new length;
// - trims are kept while they fit in it, else dropped;
// - a segment that ended where its last clip ended (within 1 ms) ends where
//   that clip ends now, with the exit cue (and the cues at the old end)
//   moved; cues past the new end are pulled back to it.
// Nothing for the clips already of that length. Every bank is looked at: a
// track can be in several.
std::vector<FieldEdit> music_length_edits(std::span<const wwiser::Root* const> banks, std::int64_t id,
                                          double duration_ms);

}  // namespace wwtools
