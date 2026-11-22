#pragma once

#include "core/json.h"
#include "core/mod_project.h"

#include <filesystem>

// project.json of a mod project: each structure is described once, as a
// list of its members (mod_project_json.cpp); reading and writing follow it.

namespace wq {

// The folders are written relative to `file` when they are near it.
json::Value project_to_json(const ModProject& project, const std::filesystem::path& file);
// Throws std::runtime_error naming the member that can't be read.
ModProject project_from_json(const json::Value& value, const std::filesystem::path& file);

}  // namespace wq
