#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QWidget;

// Settings: the XOR key bases (<name>/xorpad.bin). Shows bundled keys
// (overlaid with downloaded updates) and user keys, with filtering, adding a
// local key file, and updating bundled keys from GitHub.

namespace wq::gui {

class BusyBar;
class Session;
class XorpadUpdater;
struct XorpadUpdateResult;

class XorpadBasesDialog : public QDialog {
public:
    XorpadBasesDialog(Session& session, QWidget* parent);

private:
    void fill();
    void apply_filter();
    void add_file();
    void toggle_update();
    void finish_update(const XorpadUpdateResult& result);

    Session& session_;
    QLineEdit* filter_ = nullptr;
    QListWidget* list_ = nullptr;
    XorpadUpdater* updater_ = nullptr;
    QPushButton* update_button_ = nullptr;
    QWidget* status_row_ = nullptr;
    BusyBar* busy_bar_ = nullptr;
    QLabel* status_label_ = nullptr;
};

}  // namespace wq::gui
