#pragma once

#include "target.h"

#include <QWidget>

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class QAction;
class QActionGroup;
class QLineEdit;
class QStandardItem;
class QStandardItemModel;
class QToolButton;
class QTreeView;

// The events widget: every event of the open banks in folders (of the Wwise
// project, of their names or by bank) or in one list, with a filter. The
// menu of the filter button chooses what is shown and how it is grouped.

namespace wq::gui {

class BankReparse;

class EventsFilter;
class Session;
struct EventRow;

class EventsList final : public QWidget {
    Q_OBJECT

public:
    // In the order of the menu.
    enum class Grouping : std::uint8_t { WwiseFolders, Name, Bank, None };

    explicit EventsList(Session& session, QWidget* parent = nullptr);
    ~EventsList() override;

    void reveal(const wwiser::Object& object);
    void clear_selection();
    void rebuild();
    void rebind(const BankReparse& banks);
    void refresh();
    void refresh_language();
    const wwiser::Object* updated_event(const wwiser::Object* previous) const;

signals:
    void selected(const Target& target);
    void play_requested(const Target& target);

private:
    QToolButton* make_filter_button();
    void apply_filter();
    void choose_grouping();
    Grouping grouping(const std::vector<EventRow>& rows) const;
    void add_by_bank();
    void add_in_folders(const std::vector<EventRow>& rows, Grouping grouping);
    QStandardItem* add_event(QStandardItem& parent, const wwiser::Object& event, const QString& tooltip);
    const wwiser::Object* event_at(const QModelIndex& index) const;

    Session& session_;
    QStandardItemModel* model_ = nullptr;
    EventsFilter* filter_ = nullptr;
    QTreeView* tree_ = nullptr;
    QLineEdit* search_ = nullptr;
    QToolButton* filters_ = nullptr;
    QToolButton* fold_ = nullptr;
    QActionGroup* show_ = nullptr;
    QActionGroup* group_ = nullptr;
    QAction* count_ = nullptr;
    std::size_t total_ = 0;  // events in the list, a copy in several banks once
    std::unordered_map<const wwiser::Object*, std::vector<std::int64_t>> media_;
    std::unordered_set<std::int64_t> changed_media_;
};

}  // namespace wq::gui
