#pragma once

#include "core/changes.h"

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>
#include <wwiser/wem.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Whether a field change left a .wem and the source that plays it in step.
// Unedited game banks keep these rules (docs/wwise-files.md), so a broken one
// comes from the change. An in-bank .wem no open bank has may lie in a bank
// of the game that isn't open: only a warning.

namespace wq {

struct MediaProblem {
    IssueKind kind = IssueKind::MediaEntryBroken;
    std::int64_t media = 0;
    std::int64_t found = 0;     // what the bank says: an offset, a size, a codec plugin
    std::int64_t expected = 0;  // what the .wem says
    std::optional<wwiser::WemInfo> wem{};
};

// The DIDX entry (MediaHeader) a field is in; nullptr for other fields.
const wwiser::Object* media_entry_of(const wwiser::Field& field);
// The .wem id of a DIDX entry.
std::int64_t media_entry_id(const wwiser::Object& entry);

// The audio source (AkBankSourceData) a field is in, with what it plays;
// nullopt for other fields.
std::optional<wwiser::MediaRef> source_of(const wwiser::Field& field);

// A DIDX entry holds its .wem inside DATA at an aligned offset; one that
// sources play (`played`, the others hold plugin data) holds a whole RIFF
// .wem, or its start if the bank prefetches it.
std::optional<MediaProblem> check_media_entry(const wwiser::Root& bank, const wwiser::Object& entry, bool played);

// A copy of a .wem outside banks: in a package or a loose file.
struct StreamedCopy {
    std::uint64_t size = 0;
    std::vector<std::uint8_t> bytes;
};

// An in-bank or prefetched source finds its .wem in the loaded banks (its own
// bank first), keeps its size and names its codec. If no loaded bank keeps
// it, it plays one of the copies `outside` banks (a game that loads it
// itself, as Unreal's event packages do): an in-memory source keeps the size
// of the file, a prefetched one a size from its header to the file. Streamed
// sources aren't checked.
std::optional<MediaProblem> check_source(const wwiser::MediaRef& source, const wwiser::Hierarchy& loaded,
                                         std::span<const StreamedCopy> outside);

// A streamed or prefetched source against its streamed .wem: it names its
// codec, a streamed one keeps a size from the end of its header to the whole
// file (what it keeps in between isn't known), and the bank holds the start
// of a prefetched one. Nothing if no streamed copy is open.
std::optional<MediaProblem> check_streamed_source(const wwiser::MediaRef& source, std::span<const StreamedCopy> copies);

}  // namespace wq
