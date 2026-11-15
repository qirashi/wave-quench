#pragma once

#include "core/event_index.h"

#include <QDialog>
#include <QFutureWatcher>

#include <memory>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QTreeWidget;

// File: an event of a game folder by its Wwise reports (core/event_index.h),
// without loading the banks; the banks of the chosen events are opened. The
// index of the folder is kept while the window lives.

namespace wq::gui {

class Session;
struct BuiltIndex;

class EventSearchDialog : public QDialog {
public:
    // `folder`: where to search first; the folder chosen last if empty.
    EventSearchDialog(Session& session, const QString& folder, QWidget* parent);
    ~EventSearchDialog() override;

    // Another folder to search; the same one keeps its index.
    void set_folder(const QString& folder);

private:
    void choose_folder();
    void build_index();
    void index_built();
    void fill();
    void open_banks(const std::vector<std::size_t>& events);
    std::vector<std::size_t> selected_events() const;

    Session& session_;
    QString folder_;
    std::shared_ptr<const wq::EventIndex> index_;
    std::unique_ptr<QFutureWatcher<std::shared_ptr<BuiltIndex>>> watcher_;
    QLineEdit* folder_edit_ = nullptr;
    QLineEdit* query_ = nullptr;
    QCheckBox* absent_ = nullptr;
    QLabel* status_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QPushButton* open_ = nullptr;
    QTimer* filter_timer_ = nullptr;
};

}  // namespace wq::gui
