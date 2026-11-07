#pragma once

#include "target.hpp"

#include <QWidget>

#include <cstdint>
#include <unordered_map>
#include <vector>

class QLabel;
class QLineEdit;
class QStandardItemModel;
class QToolButton;
class QTreeView;

// The events widget, as Wwise's Event Viewer: every event of the open banks
// grouped by bank, a filter and quick choices (with .wem, with replacements).

namespace wwgui {

class EventsFilter;
class Session;

class EventsList final : public QWidget {
    Q_OBJECT

public:
    explicit EventsList(Session& session, QWidget* parent = nullptr);

    void rebuild();
    void refresh();
    void set_filter(const QString& text);

signals:
    void selected(const Target& target);
    void play_requested(const Target& target);

private:
    QWidget* make_choices();
    void apply_filter();
    void update_count();
    const wwiser::Object* event_at(const QModelIndex& index) const;

    Session& session_;
    QStandardItemModel* model_ = nullptr;
    EventsFilter* filter_ = nullptr;
    QTreeView* tree_ = nullptr;
    QLineEdit* search_ = nullptr;
    QToolButton* all_ = nullptr;
    QToolButton* with_media_ = nullptr;
    QToolButton* changed_ = nullptr;
    QLabel* count_ = nullptr;
    std::unordered_map<const wwiser::Object*, std::vector<std::int64_t>> media_;
};

}  // namespace wwgui
