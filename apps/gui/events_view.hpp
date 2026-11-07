#pragma once

#include <QWidget>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QModelIndex;
class QTreeView;

namespace wwiser {
class Object;
}

// Screen 1: events and the .wem they play, with the inspector of the
// selected row. Replacing a .wem: the button or a drop on the row.

namespace wwgui {

class EventsFilter;
class EventsModel;
class Inspector;
class Playback;
class Session;

class EventsView final : public QWidget {
    Q_OBJECT

public:
    EventsView(Session& session, Playback& playback, QWidget* parent = nullptr);

    void rebuild();
    void refresh();
    void set_search(const QString& text);

signals:
    void show_in_tree(const wwiser::Object* object);

private:
    QWidget* make_filters();
    void fill_banks();
    void apply_filter();
    void update_count();
    void show_details();
    void show_media(std::int64_t id, const wwiser::Object* owner);
    void show_object(const QModelIndex& index);
    void replace(std::int64_t id);
    void replace_with(std::int64_t id, const QString& file);
    void extract(std::int64_t id);
    void extract_all(const std::vector<std::int64_t>& ids, const QString& name);
    void toggle_playback();
    QModelIndex current_source() const;
    // The .wem of the selected row: its own or the one of a sound.
    std::optional<std::int64_t> current_media() const;

    Session& session_;
    Playback& playback_;
    EventsModel* model_ = nullptr;
    EventsFilter* filter_ = nullptr;
    QTreeView* tree_ = nullptr;
    Inspector* inspector_ = nullptr;
    QLineEdit* search_ = nullptr;
    QCheckBox* only_media_ = nullptr;
    QCheckBox* only_changed_ = nullptr;
    QComboBox* bank_ = nullptr;
    QLabel* count_ = nullptr;
};

}  // namespace wwgui
