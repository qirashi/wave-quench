#pragma once

#include "core/workspace.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

// Names of .wem a person recognises, for files taken out of the banks.

namespace wwtools {

// The name of the sound or music track that plays the .wem, if known, else
// the first event (by name) that reaches it. Ids with neither are left out.
std::unordered_map<std::int64_t, std::string> media_names(const Workspace& workspace);

// "<name> [<id>]" with the characters a Windows file name can't have
// replaced, or "<id>" without a name. The id in brackets lets the file be
// matched back to its .wem.
std::string media_file_stem(std::int64_t id, std::string_view name);

}  // namespace wwtools
