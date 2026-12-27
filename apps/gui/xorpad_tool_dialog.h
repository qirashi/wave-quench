#pragma once

#include "core/xorpad_apply.h"

#include <QDialog>
#include <QFutureWatcher>

#include <cstdint>
#include <optional>
#include <stop_token>
#include <string>
#include <variant>
#include <vector>

class QCheckBox;
class QComboBox;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QRadioButton;
class QWidget;

// Utilities: apply a xorpad.bin key to selected .bnk files or a folder of banks
// to encrypt or decrypt their BKHD headers.

namespace wq::gui {

class Session;

class XorpadToolDialog final : public QDialog {
public:
    XorpadToolDialog(Session& session, QWidget* parent);
    ~XorpadToolDialog() override;

protected:
    void closeEvent(QCloseEvent* event) override;
    void reject() override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    using Result = std::variant<wq::XorpadReport, std::string>;

    QWidget* path_row(QLineEdit* edit, QPushButton*& browse_out, bool is_folder, const QString& kind,
                      const QString& title, const QString& filter = {});
    void populate_keys();
    void update_source_mode();
    void update_output_mode();
    void update_key_state();
    void update_file_controls();
    void update_open_button();
    void add_bank_files(const QStringList& paths);
    void choose_bank_files();
    void remove_selected_files();
    void clear_files();
    std::optional<std::vector<std::uint8_t>> load_selected_key(QString& error_out) const;
    void save_settings() const;
    void start();
    void stop();
    void finished();
    void set_running(bool running);
    void log(const QString& line);

    Session& session_;
    QRadioButton* files_mode_ = nullptr;
    QRadioButton* folder_mode_ = nullptr;
    QWidget* files_panel_ = nullptr;
    QWidget* folder_panel_ = nullptr;
    QListWidget* files_list_ = nullptr;
    QPushButton* add_files_button_ = nullptr;
    QPushButton* remove_files_button_ = nullptr;
    QPushButton* clear_files_button_ = nullptr;
    QLabel* files_count_ = nullptr;
    QLineEdit* folder_edit_ = nullptr;
    QPushButton* folder_browse_ = nullptr;
    QCheckBox* recursive_check_ = nullptr;

    QComboBox* key_combo_ = nullptr;
    QWidget* key_file_row_ = nullptr;
    QLabel* key_file_label_ = nullptr;
    QLineEdit* key_file_edit_ = nullptr;
    QPushButton* key_file_browse_ = nullptr;
    QLabel* key_info_ = nullptr;

    QComboBox* action_combo_ = nullptr;
    QComboBox* output_combo_ = nullptr;
    QCheckBox* backup_check_ = nullptr;
    QWidget* output_folder_row_ = nullptr;
    QLabel* output_folder_label_ = nullptr;
    QLineEdit* output_folder_edit_ = nullptr;
    QPushButton* output_folder_browse_ = nullptr;

    QProgressBar* progress_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QPushButton* start_button_ = nullptr;
    QPushButton* stop_button_ = nullptr;
    QPushButton* open_button_ = nullptr;

    QFutureWatcher<Result> watcher_;
    std::stop_source stop_source_;
    bool close_when_done_ = false;
    bool running_ = false;
    QString last_open_folder_;
};

}  // namespace wq::gui
