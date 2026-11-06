#pragma once

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTreeWidget;
class QVBoxLayout;

namespace wwtools {
struct SaveOptions;
}

// Screen 4: the edits grouped by file, each can be reverted; the checks of
// the new .wem; where and how the edited files are written.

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
    void fill_outputs();
    void load_settings();
    void store_settings() const;
    void choose_folder();
    wwtools::SaveOptions options() const;
    bool in_place() const;

    Session& session_;
    QTreeWidget* changes_ = nullptr;
    QListWidget* issues_ = nullptr;
    QLabel* summary_ = nullptr;
    QComboBox* target_ = nullptr;  // ModFolder, InPlace
    QLineEdit* folder_ = nullptr;
    QPushButton* browse_ = nullptr;
    QCheckBox* keep_structure_ = nullptr;
    QCheckBox* verify_ = nullptr;
    QLabel* outputs_ = nullptr;
    QPushButton* save_ = nullptr;
};

}  // namespace wwgui
