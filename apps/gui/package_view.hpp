#pragma once

#include "playback.hpp"

#include <wwiser/package.hpp>

#include <QWidget>

#include <cstddef>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSortFilterProxyModel;
class QTabBar;
class QTableView;

// Screen 3: the tables of a .pck (banks, streamed .wem, external sources),
// extraction and replacement of entries.

namespace wwgui {

class Inspector;
class PackageModel;
class Session;

class PackageView final : public QWidget {
    Q_OBJECT

public:
    PackageView(Session& session, Playback& playback, QWidget* parent = nullptr);

    void rebuild();
    void refresh();
    void show_package(std::size_t index);

signals:
    void open_events(const QString& search);

private:
    QWidget* make_header();
    QWidget* make_actions();
    void fill_packages();
    void show_table();
    void update_tabs();
    void show_details();
    void extract_selected();
    void extract_everything();
    void replace_current();
    std::optional<std::size_t> current_package() const;
    Playback::Sound entry_sound(std::size_t package, const wwiser::PackageEntry& entry) const;

    Session& session_;
    Playback& playback_;
    PackageModel* model_ = nullptr;
    QSortFilterProxyModel* filter_ = nullptr;
    QTableView* table_ = nullptr;
    Inspector* inspector_ = nullptr;
    QComboBox* package_ = nullptr;
    QTabBar* tabs_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* selection_ = nullptr;
    QPushButton* extract_ = nullptr;
    QPushButton* replace_ = nullptr;
};

}  // namespace wwgui
