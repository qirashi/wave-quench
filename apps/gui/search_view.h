#pragma once

#include "target.h"

#include "core/object_search.h"

#include <QWidget>

#include <cstddef>
#include <cstdint>
#include <optional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

// The search widget: objects of the open banks by their settings
// (core/object_search.h): what loops, what plays on a bus, how the .wem of a
// source is kept, any setting of the property editor. A click shows the
// object, Space plays it. The rows keep the bank and the id: after an edit
// the search runs again on the new trees (once shown, if it is hidden).

namespace wq::gui {

class BusPicker;
class Session;

class SearchView final : public QWidget {
    Q_OBJECT

public:
    explicit SearchView(Session& session, QWidget* parent = nullptr);

    void rebuild();  // files changed, structure edits: the buses are others, the objects are searched again
    void refresh();  // field edits: the values of the found objects again
    void focus_search();

protected:
    void showEvent(QShowEvent* event) override;

signals:
    void selected(const Target& target);
    void play_requested(const Target& target);

private:
    QWidget* make_loop_page();
    QWidget* make_bus_page();
    QWidget* make_storage_page();
    QWidget* make_property_page();
    void fill_buses();
    std::optional<wq::SearchQuery> query() const;
    void search();
    void show_hits(const wq::SearchQuery& query);
    void update_values();
    QString value_text(const wq::SearchQuery& query, const wq::SearchHit& hit) const;
    const wwiser::Object* object_at(const QTreeWidgetItem* item) const;

    Session& session_;
    QComboBox* kind_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    BusPicker* bus_ = nullptr;
    QCheckBox* inherited_ = nullptr;
    QComboBox* storage_ = nullptr;
    QComboBox* property_ = nullptr;
    QComboBox* compare_ = nullptr;
    QLineEdit* number_ = nullptr;
    QLabel* count_ = nullptr;
    QTreeWidget* results_ = nullptr;
    std::optional<wq::SearchQuery> last_;  // run again after files change
    bool buses_stale_ = false;
    bool stale_ = false;                   // files changed while hidden: run again when shown
    bool values_stale_ = false;            // fields edited while hidden: values again when shown
};

}  // namespace wq::gui
