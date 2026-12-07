#pragma once

#include "i18n/language.h"
#include "project/project_export.h"
#include "project/project_model.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

// Saves a project model: the .wproj, every work unit (an empty Default
// Work Unit in each category that has none) in its category folder.

namespace wq::project {

// wq::write_bytes with the error in that language.
void write_project_file(const std::filesystem::path& file, std::span<const std::uint8_t> bytes,
                        i18n::Language language);

// Throws std::runtime_error, in that language, if a file can't be written.
void write_project_files(ProjectModel& model, const std::filesystem::path& folder, ProjectVersion version,
                         i18n::Language language);

std::string project_document(const ProjectModel& model, ProjectVersion version);

// The text of a work unit file.
std::string work_unit_document(const WorkUnit& unit, ProjectVersion version);

}  // namespace wq::project
