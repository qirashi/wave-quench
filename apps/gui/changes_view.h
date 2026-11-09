#pragma once

#include "core/changes.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QToolButton;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace wwtools {
struct SaveOptions;
}

// The changes widget: the edits grouped by file, each can be reverted; the
// checks of the new .wem; where and how the edited files are written.

namespace wwgui {

class Session;

class ChangesView final : public QWidget {
    Q_OBJECT

public:
    explicit ChangesView(Session& session, QWidget* parent = nullptr);

    void refresh();
    // Saves with the options of this screen; asks for the mod folder if none is set.
    bool save();

private:
    QWidget* make_list();
    QWidget* make_options();
    void fill_changes();
    void fill_issues();
    void add_packed_copies(QTreeWidgetItem* group, wwtools::FileRef package);
    int add_new_media(QTreeWidgetItem* group, wwtools::FileRef package);
    void fill_outputs();
    void load_settings();
    void store_settings() const;
    void choose_folder();
    wwtools::SaveOptions options() const;
    bool in_place() const;

    Session& session_;
    QTreeWidget* changes_ = nullptr;
    QListWidget* issues_ = nullptr;
    QWidget* checks_ = nullptr;  // the title and the list of the issues
    QLabel* summary_ = nullptr;
    QToolButton* where_ = nullptr;  // unfolds the options
    QGroupBox* target_group_ = nullptr;
    QComboBox* target_ = nullptr;  // ModFolder, InPlace
    QLineEdit* folder_ = nullptr;
    QPushButton* browse_ = nullptr;
    QCheckBox* keep_structure_ = nullptr;
    QCheckBox* verify_ = nullptr;
    QPushButton* save_ = nullptr;
};

}  // namespace wwgui
