#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Folders of the events view. Banks keep no folders of the Wwise project:
// they come from the object paths of SoundbanksInfo when it has them, or
// from the parts of the event names.

namespace wq {

// The names of the folders an event is in, from the top.
using FolderPath = std::vector<std::string>;

// "\Events\Weapons\Guns\Play_Shot" -> {"Weapons", "Guns"}: the folders under
// "Events", without the event itself. A doubled "\\" (the JSON escape) is one
// separator.
FolderPath folders_of_object_path(std::string_view object_path);

// Folders from the parts of the names between "_", for each name:
// - names that share a part go to one folder when there are at least
//   `min_events` of them; the others stay a level up;
// - a part shared by every name of a level makes no folder of its own;
// - parts the names of a folder all share next are joined to its name
//   ("amb_map" rather than "amb" with one "map" in it);
// - a leading verb ("play", "stop", "ev"…) is skipped, so Play_ and Stop_ of
//   one thing stay together;
// - the last part is the event itself and makes no folder; folders nest at
//   most three deep.
// Letter case doesn't matter; a folder is named as its first name spells it.
std::vector<FolderPath> folders_by_name(std::span<const std::string> names, std::size_t min_events = 4);

}  // namespace wq
