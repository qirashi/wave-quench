#pragma once

#include "target.h"

#include "core/changes.h"

#include <QWidget>

#include <filesystem>

class QAbstractButton;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QToolButton;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace wq {
struct SaveOptions;
}

// The changes widget: the edits grouped by file, each can be reverted; the
// checks of the new .wem; where and how the edited files are written.

namespace wq::gui {

class Session;

class ChangesView final : public QWidget {
    Q_OBJECT

public:
    explicit ChangesView(Session& session, QWidget* parent = nullptr);

    void refresh();
    // Writes the changed files with the options of this screen; asks for the
    // mod folder if none is set.
    bool export_mod();
    // The mod folder the export writes to; a mod project keeps it.
    std::filesystem::path export_folder() const;
    void set_export_folder(const QString& folder);

signals:
    void selected(const Target& target);  // a change clicked: what it edited

private:
    QWidget* make_list();
    QWidget* make_options();
    void fill_changes();
    void show_change(const QTreeWidgetItem* item);
    void fill_issues();
    QWidget* issue_actions(std::size_t index);
    void connect_revert(QAbstractButton* button, std::size_t index);
    bool add_packed_copies(QTreeWidgetItem* group, wq::FileRef package);
    int add_new_media(QTreeWidgetItem* group, wq::FileRef package);
    void fill_outputs();
    void load_settings();
    void store_settings() const;
    void choose_folder();
    wq::SaveOptions options() const;
    bool in_place() const;

    Session& session_;
    QTreeWidget* changes_ = nullptr;
    QTreeWidget* issues_ = nullptr;
    QWidget* checks_ = nullptr;  // the block of the issues, hidden while there are none
    QLabel* summary_ = nullptr;
    QToolButton* where_ = nullptr;  // unfolds the options
    QGroupBox* target_group_ = nullptr;
    QComboBox* target_ = nullptr;  // ModFolder, InPlace
    QLineEdit* folder_ = nullptr;
    QPushButton* browse_ = nullptr;
    QCheckBox* keep_structure_ = nullptr;
    QCheckBox* verify_ = nullptr;
    QPushButton* export_ = nullptr;
};

}  // namespace wq::gui
