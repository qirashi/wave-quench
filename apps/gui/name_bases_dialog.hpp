#pragma once

#include <QDialog>

class QTreeWidget;
class QTreeWidgetItem;

// Utilities: the name bases (.wwnames) with a check box each. A base that is
// turned on names the IDs of the open banks at once and from then on at
// every load; new bases are off. "Добавить…" copies a base into the folder
// of the user's bases.

namespace wwgui {

class Session;

class NameBasesDialog : public QDialog {
public:
    NameBasesDialog(Session& session, QWidget* parent);

private:
    void fill();
    void add_files();
    void toggled(QTreeWidgetItem* item, int column);

    Session& session_;
    QTreeWidget* list_ = nullptr;
};

}  // namespace wwgui
