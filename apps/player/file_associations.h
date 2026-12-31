#pragma once

class QWidget;

namespace wq::player {

#ifdef _WIN32
void show_file_associations_dialog(QWidget* parent);
#endif

}  // namespace wq::player
