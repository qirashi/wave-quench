#pragma once

#include <QDialog>
#include <QMap>

#include <memory>

class QLabel;
class QListWidget;
class QPushButton;
class QWidget;

// Utilities: the name bases (.wqn) with a check box each. A base that is
// turned on and applied names the IDs of the open banks and from then on at
// every load; new bases are off. "Добавить…" copies a base into the folder
// of the user's bases. "Обновить" checks and downloads updates for bundled
// bases from GitHub into the separate updates cache folder.

namespace wq::gui {

class BusyBar;
class NameBaseUpdater;
struct NameBaseUpdateResult;
class Session;

class NameBasesDialog : public QDialog {
    Q_OBJECT

public:
    NameBasesDialog(Session& session, QWidget* parent);
    void refresh();

signals:
    void bases_changed();

private:
    void fill();
    struct Listing;
    std::shared_ptr<const Listing> listing_;
    unsigned generation_ = 0;
    void show_listing();
    void import_media();
    void add_files();
    void toggle_update();
    void finish_update(const NameBaseUpdateResult& result);

    Session& session_;
    QListWidget* list_ = nullptr;
    NameBaseUpdater* updater_ = nullptr;
    QPushButton* import_button_ = nullptr;
    QPushButton* update_button_ = nullptr;
    QWidget* status_row_ = nullptr;
    BusyBar* busy_bar_ = nullptr;
    QLabel* status_label_ = nullptr;
    QMap<QString, bool> pending_;
};

}  // namespace wq::gui
