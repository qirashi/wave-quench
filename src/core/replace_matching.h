#pragma once

#include "core/workspace.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Which .wem the files of a folder replace, by their names:
// - "123456.wav" or "<any name> [123456].wav" (as extraction names them):
//   the .wem with that id;
// - "<event>.wav": the .wem the event plays;
// - "<sound or music track>.wav": the .wem of that object;
// - "<source file>.wav": the .wem made from it, as the bank reports list it.
// Names are compared without case, as extraction writes them (characters a
// file name can't have are "_"). A name of a voice gives its .wem in the
// voice language (Workspace::voice_language), without one in every
// language: a .wem in each language isn't "several".

namespace wq {

enum class MatchKind : std::uint8_t { Id, Event, Object, Source };

// A file and the .wem it replaces.
struct FileMatch {
    std::filesystem::path file;
    std::int64_t id = 0;
    MatchKind kind = MatchKind::Id;
    std::string name;  // the event, object or source file; empty for MatchKind::Id
};

enum class MissReason : std::uint8_t {
    UnknownId,     // no bank or package knows the id
    NotLoaded,     // the banks play it, but no copy is open (its .pck or .wem)
    UnknownName,   // neither an id nor the name of an event, object or source file
    SeveralMedia,  // the event or object plays several .wem of a language: `candidates`
    SeveralFiles,  // another file replaces the same .wem: `candidates` has it
};

// A file that replaces nothing.
struct FileMiss {
    std::filesystem::path file;
    MissReason reason = MissReason::UnknownId;
    MatchKind kind = MatchKind::Id;
    std::string name;
    std::vector<std::int64_t> candidates;  // .wem that are open
};

struct MatchPlan {
    std::vector<FileMatch> matches;  // by file
    std::vector<FileMiss> misses;
};

// "123456" and "name [123456]" give 123456; other stems nullopt.
std::optional<std::int64_t> id_in_stem(std::string_view stem);

// With `every_media` a name of several .wem replaces all of them (variations
// of a random container), else it is a SeveralMedia miss. An id beats a
// name: a file that names a .wem another file has by id is a SeveralFiles
// miss; so are two files of the same .wem found the same way.
MatchPlan match_files(const Workspace& workspace, std::span<const std::filesystem::path> files,
                      bool every_media = false);

}  // namespace wq
