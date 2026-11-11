#pragma once

#include "project/project_export.h"

class QWidget;

// Export of the open banks and packages to a project for the chosen version
// of Wwise: the folder dialog, the work on a worker thread with a progress window, the report
// in the log.

namespace wq::gui {

class Session;

namespace project_actions {

void export_project(QWidget* parent, Session& session, wq::project::ProjectVersion version);

}  // namespace project_actions
}  // namespace wq::gui
