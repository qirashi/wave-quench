#pragma once

#include "core/workspace.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// Names of .wem a person recognises, for files taken out of the banks.

namespace wq {

// The name of the source file of the .wem as the bank reports list it
// ("Invis_Loop_High" of "Abilities\Invis_Loop_High.wav"), else of the sound or
// music track that plays it, else of the first event (by name) that reaches
// it. Ids with none are left out.
std::unordered_map<std::int64_t, std::string> media_names(const Workspace& workspace);

// Prefer the report for the requested language, then a WAV alias (including [Media]).
std::string_view raw_media_source_wav(const wwiser::Names* names, std::int64_t id, std::string_view language);

// The source .wav of a .wem from the names, without its folder and
// extension; empty if the names have none.
std::string source_file_name(const wwiser::Names* names, std::int64_t id, std::string_view language = {});

// Relative path of the source .wav without its extension
// ("dog_tags/hangar/dt_tab_01"), sanitized for the filesystem; empty if the
// loaded reports have none.
std::filesystem::path source_file_path(const wwiser::Names* names, std::int64_t id, std::string_view language = {});

// "<name> [<id>]" with the characters a Windows file name can't have
// replaced, or "<id>" without a name. The id in brackets lets the file be
// matched back to its .wem.
std::string media_file_stem(std::int64_t id, std::string_view name);

// The name as media_file_stem() writes it, without the id.
std::string safe_file_name(std::string_view name);
bool valid_file_component(std::string_view name);

// A path name ("\Actor-Mixer Hierarchy\...\shot") gives its last part.
std::string last_part(std::string name);

// The .wem played anywhere under an event, in the order found; may repeat.
std::vector<std::int64_t> event_media(const wwiser::Hierarchy& hierarchy, const wwiser::Object& event);

}  // namespace wq
