#pragma once

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <unordered_set>
#include <vector>

// The .wem a bank streams. Its in-bank .wem: wwiser::bank_media and media_bytes.

namespace wq {

// The codec plugin a source of a .wem with that format tag has (ulPluginID:
// the codec << 16, company 0, type 1 Codec): PCM 1, ADPCM 2 (IMA and
// PTADPCM), Vorbis 4, Opus 0x13, WEM Opus 0x14. None for other tags.
std::optional<std::int64_t> codec_plugin(std::uint16_t format_tag) noexcept;

// Ids of the .wem whose start the bank keeps for its prefetched sources; the
// rest of the file is streamed.
std::unordered_set<std::int64_t> prefetched_media(const wwiser::Root& bank);

// Ids of the .wem the bank's sources stream from a .pck or a loose file
// (prefetched ones too), in the bank's order.
std::vector<std::int64_t> streamed_media(const wwiser::Root& bank);

// All valid media IDs referenced by an object (AkBankSourceData including
// non-codec plugins and legacy uFileID, FxBase/AudioDevice AkMediaMap, and
// CAkMusicTrack pPlaylist AkTrackSrcInfo), deduplicated in bank order.
std::vector<std::int64_t> referenced_media(const wwiser::Object& object);

// Whether `field` is one of the media-ID reference fields handled by referenced_media().
bool is_media_reference_field(const wwiser::Field& field);

}  // namespace wq
