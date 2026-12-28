#pragma once

#include "target.h"

#include "core/changes.h"

#include <QWidget>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>

class QAbstractButton;
class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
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
    // How the export writes: a mod project keeps it, new files start with
    // the defaults.
    wq::SaveOptions export_options() const;
    void set_export_options(const wq::SaveOptions& options);

signals:
    void selected(const Target& target);  // a change clicked: what it edited

private:
    QWidget* make_list();
    QWidget* make_options();
    void fill_changes(std::span<const std::optional<std::size_t>> blockers);
    void show_change(const QTreeWidgetItem* item);
    void fill_issues(std::span<const std::optional<std::size_t>> blockers);
    QWidget* issue_actions(const wq::Issue& issue, std::optional<std::size_t> blocker);
    void connect_revert(QAbstractButton* button, std::size_t index, std::optional<std::size_t> blocker);
    bool add_packed_copies(QTreeWidgetItem* group, wq::FileRef package);
    int add_new_media(QTreeWidgetItem* group, std::span<const std::size_t> indices);
    void fill_outputs();
    void choose_folder();
    bool in_place() const;
    wq::HeaderMode selected_header_mode() const;

    Session& session_;
    QTreeWidget* changes_ = nullptr;
    QTreeWidget* issues_ = nullptr;
    QWidget* checks_ = nullptr;  // the block of the issues, hidden while there are none
    QLabel* summary_ = nullptr;
    QPushButton* where_ = nullptr;  // unfolds the options
    QGroupBox* target_group_ = nullptr;
    QComboBox* target_ = nullptr;  // ModFolder, InPlace
    QLineEdit* folder_ = nullptr;
    QPushButton* browse_ = nullptr;
    QCheckBox* keep_structure_ = nullptr;
    QCheckBox* verify_ = nullptr;
    QWidget* header_row_ = nullptr;
    QComboBox* bank_header_ = nullptr;  // HeaderMode
    QLabel* header_warning_ = nullptr;
    std::optional<wq::HeaderMode> bank_header_choice_;
    QPushButton* export_ = nullptr;
};

}  // namespace wq::gui
