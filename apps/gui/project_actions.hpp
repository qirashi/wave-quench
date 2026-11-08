#pragma once

class QWidget;

// Export of the open banks and packages to a Wwise project: the folder
// dialog, the work on a worker thread with a progress window, the report
// in the log.

namespace wwgui {

class Session;

namespace project_actions {

void export_wwise_project(QWidget* parent, Session& session);

}  // namespace project_actions
}  // namespace wwgui
