#pragma once

#include "i18n/language.h"
#include "project/project_model.h"

#include <filesystem>

// Saves a project model: the .wproj, every work unit (an empty Default
// Work Unit in each category that has none) in its category folder.

namespace wwtools::project {

// Throws std::runtime_error, in that language, if a file can't be written.
void write_project_files(ProjectModel& model, const std::filesystem::path& folder, i18n::Language language);

// The text of a .wproj for Wwise 2019.2.
std::string project_document(const ProjectModel& model);

// The text of a work unit file.
std::string work_unit_document(const WorkUnit& unit);

}  // namespace wwtools::project
