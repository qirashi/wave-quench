#pragma once
#include <QString>
class QWidget;
namespace wq::gui {
class Session;
void show_fnv_dialog(QWidget* parent, Session& session, const QString& initial = {});
}
