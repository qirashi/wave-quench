#pragma once

#include "core/replace_matching.h"
#include "core/workspace.h"

#include <QString>

#include <filesystem>
#include <optional>
#include <span>
#include <vector>

class QWidget;

// The report before the sounds of a folder replace .wem: what takes the place
// of what and where its copies are (a bank's start, the .pck), what found no
// .wem and why, where a name has several. Nothing changes until it is
// confirmed.

namespace wwgui {

// The matches to replace; none if the window is closed.
std::optional<std::vector<wwtools::FileMatch>> confirm_folder_replacement(
    QWidget* parent, const wwtools::Workspace& workspace, const QString& folder,
    std::span<const std::filesystem::path> files);

}  // namespace wwgui
