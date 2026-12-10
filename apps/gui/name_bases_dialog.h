#pragma once

#include <QDialog>
#include <QMap>

class QListWidget;

// Utilities: the name bases (.wqn) with a check box each. A base that is
// turned on and applied names the IDs of the open banks and from then on at
// every load; new bases are off. "Добавить…" copies a base into the folder
// of the user's bases.

namespace wq::gui {

class Session;

class NameBasesDialog : public QDialog {
public:
    NameBasesDialog(Session& session, QWidget* parent);

private:
    void fill();
    void add_files();

    Session& session_;
    QListWidget* list_ = nullptr;
    QMap<QString, bool> pending_;
};

}  // namespace wq::gui
