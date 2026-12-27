#include "xorpad_tool_dialog.h"

#include "application.h"
#include "blocks.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "title_bar.h"
#include "xorpad_store.h"

#include "core/files.h"
#include "core/loader.h"
#include "icons/icons.h"

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QSet>
#include <QShortcut>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>

namespace wq::gui {
namespace {

const QString kSourceModeKey = QStringLiteral("xorpadTool/sourceMode");
const QString kFolderKey = QStringLiteral("xorpadTool/folder");
const QString kRecursiveKey = QStringLiteral("xorpadTool/recursive");
const QString kKeyIdKey = QStringLiteral("xorpadTool/keyId");
const QString kCustomKeyFileKey = QStringLiteral("xorpadTool/customKeyFile");
const QString kActionKey = QStringLiteral("xorpadTool/action");
const QString kInPlaceKey = QStringLiteral("xorpadTool/inPlace");
const QString kBackupKey = QStringLiteral("xorpadTool/backup");
const QString kOutputFolderKey = QStringLiteral("xorpadTool/outputFolder");

const QString kSessionKeyId = QStringLiteral("session");
const QString kCustomKeyId = QStringLiteral("custom");

constexpr int kKeyIdRole = Qt::UserRole;
constexpr int kKeyFileRole = Qt::UserRole + 1;
constexpr qsizetype kHexPreviewFullLimit = 32;
constexpr qsizetype kHexPreviewTruncated = 24;
constexpr int kHexWordBytes = 4;
constexpr int kMaxFailuresShown = 200;

QLabel* section_title(Text key, QWidget* parent) {
    auto* label = localized(new QLabel(parent), key);
    label->setObjectName(QStringLiteral("sectionTitle"));
    return label;
}

QString format_hex_preview(std::span<const std::uint8_t> bytes) {
    const qsizetype size = static_cast<qsizetype>(bytes.size());
    const bool truncated = size > kHexPreviewFullLimit;
    const qsizetype count = truncated ? kHexPreviewTruncated : size;
    QStringList groups;
    for (qsizetype i = 0; i < count; i += kHexWordBytes) {
        const qsizetype len = std::min<qsizetype>(kHexWordBytes, count - i);
        groups.append(QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(bytes.data() + i), len).toHex()));
    }
    QString text = groups.join(QLatin1Char(' '));
    if (truncated) {
        text += QStringLiteral("…");
    }
    return text;
}

QString key_error_text(wq::XorpadKeyError error) {
    switch (error) {
        case wq::XorpadKeyError::None: return {};
        case wq::XorpadKeyError::Empty: return tx(Text::XorpadToolKeyEmpty);
        case wq::XorpadKeyError::TooShort: return tx(Text::XorpadToolKeyTooShort);
        case wq::XorpadKeyError::NonZeroPrefix: return tx(Text::XorpadToolKeyNonZeroPrefix);
        case wq::XorpadKeyError::ZeroVersionMask: return tx(Text::XorpadToolKeyZeroVersionMask);
    }
    return {};
}

QString failure_reason_text(const wq::XorpadFileResult& failure) {
    switch (failure.failure) {
        case wq::XorpadFailureKind::TooShort: return tx(Text::XorpadToolFailTooShort);
        case wq::XorpadFailureKind::NotABank: return tx(Text::XorpadToolFailNotABank);
        case wq::XorpadFailureKind::DifferentKey: return tx(Text::XorpadToolFailDifferentKey);
        case wq::XorpadFailureKind::IoError: return qs(failure.detail);
        case wq::XorpadFailureKind::None: return qs(failure.detail);
    }
    return qs(failure.detail);
}

QString normalized_path_key(const QString& path) {
    return qs(wq::file_key(to_path(path)));
}

}  // namespace

XorpadToolDialog::XorpadToolDialog(Session& session, QWidget* parent) : QDialog(parent), session_(session) {
    localized(this, Text::XorpadToolTitle, &QWidget::setWindowTitle);
    setAttribute(Qt::WA_DeleteOnClose);
    setAcceptDrops(true);
    resize(660, 640);

    // 1. Banks section
    files_mode_ = localized(new QRadioButton(this), Text::XorpadToolSelectedBanks);
    folder_mode_ = localized(new QRadioButton(this), Text::XorpadToolFolderWithBanks);
    auto* mode_row = new QHBoxLayout;
    mode_row->addWidget(files_mode_);
    mode_row->addWidget(folder_mode_);
    mode_row->addStretch();

    files_panel_ = new QWidget(this);
    auto* files_layout = new QVBoxLayout(files_panel_);
    files_layout->setContentsMargins(0, 0, 0, 0);
    files_layout->setSpacing(6);
    files_list_ = new QListWidget(files_panel_);
    files_list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    files_list_->setMinimumHeight(110);
    files_layout->addWidget(list_block(files_list_, files_panel_), 1);

    auto* files_buttons = new QHBoxLayout;
    add_files_button_ = localized(new QPushButton(files_panel_), Text::XorpadToolAddFiles);
    remove_files_button_ = localized(new QPushButton(files_panel_), Text::XorpadToolRemove);
    clear_files_button_ = localized(new QPushButton(files_panel_), Text::XorpadToolClear);
    files_count_ = new QLabel(files_panel_);
    files_count_->setObjectName(QStringLiteral("muted"));
    auto* drop_hint = localized(new QLabel(files_panel_), Text::XorpadToolDropHint);
    drop_hint->setObjectName(QStringLiteral("muted"));
    files_buttons->addWidget(add_files_button_);
    files_buttons->addWidget(remove_files_button_);
    files_buttons->addWidget(clear_files_button_);
    files_buttons->addSpacing(8);
    files_buttons->addWidget(drop_hint);
    files_buttons->addStretch();
    files_buttons->addWidget(files_count_);
    files_layout->addLayout(files_buttons);

    folder_panel_ = new QWidget(this);
    auto* folder_layout = new QVBoxLayout(folder_panel_);
    folder_layout->setContentsMargins(0, 0, 0, 0);
    folder_layout->setSpacing(6);
    folder_edit_ = new QLineEdit(folder_panel_);
    folder_edit_->setText(settings().value(kFolderKey).toString());
    folder_layout->addWidget(path_row(folder_edit_, folder_browse_, true, QStringLiteral("xorpad-tool-input"),
                                      tx(Text::XorpadToolChooseFolder)));
    recursive_check_ = localized(new QCheckBox(folder_panel_), Text::XorpadToolIncludeSubfolders);
    recursive_check_->setChecked(settings().value(kRecursiveKey, true).toBool());
    folder_layout->addWidget(recursive_check_);

    const bool use_folder =
        settings().value(kSourceModeKey, QStringLiteral("folder")).toString() == QStringLiteral("folder");
    (use_folder ? folder_mode_ : files_mode_)->setChecked(true);

    // 2. XOR key section
    key_combo_ = new QComboBox(this);
    key_file_edit_ = new QLineEdit(this);
    key_file_edit_->setText(settings().value(kCustomKeyFileKey).toString());
    key_file_row_ = path_row(key_file_edit_, key_file_browse_, false, QStringLiteral("xorpads"),
                             tx(Text::XorpadToolChooseKeyFile), tx(Text::SessionXorpadFiles));
    key_file_label_ = localized(new QLabel(this), Text::XorpadToolKeyFileLabel);

    auto* key_form = new QFormLayout;
    key_form->addRow(localized(new QLabel(this), Text::XorpadToolKeyLabel), key_combo_);
    key_form->addRow(key_file_label_, key_file_row_);

    key_info_ = new QLabel(this);
    key_info_->setObjectName(QStringLiteral("muted"));
    key_info_->setTextFormat(Qt::PlainText);
    key_info_->setWordWrap(true);

    // 3. Options section
    action_combo_ = new QComboBox(this);
    add_localized_item(*action_combo_, Text::XorpadToolEncrypt, static_cast<int>(wq::XorpadAction::Encrypt));
    add_localized_item(*action_combo_, Text::XorpadToolDecrypt, static_cast<int>(wq::XorpadAction::Decrypt));
    if (const int idx = action_combo_->findData(settings().value(kActionKey, 0).toInt()); idx >= 0) {
        action_combo_->setCurrentIndex(idx);
    }

    output_combo_ = new QComboBox(this);
    add_localized_item(*output_combo_, Text::XorpadToolOverwriteOriginals, true);
    add_localized_item(*output_combo_, Text::XorpadToolSaveToFolder, false);
    const bool in_place = settings().value(kInPlaceKey, true).toBool();
    output_combo_->setCurrentIndex(in_place ? 0 : 1);

    backup_check_ = localized(new QCheckBox(this), Text::XorpadToolCreateBackup);
    backup_check_->setChecked(settings().value(kBackupKey, false).toBool());

    output_folder_edit_ = new QLineEdit(this);
    output_folder_edit_->setText(settings().value(kOutputFolderKey).toString());
    output_folder_row_ = path_row(output_folder_edit_, output_folder_browse_, true,
                                  QStringLiteral("xorpad-tool-output"), tx(Text::XorpadToolChooseOutputFolder));
    output_folder_label_ = localized(new QLabel(this), Text::XorpadToolOutputFolderLabel);

    auto* options_form = new QFormLayout;
    options_form->addRow(localized(new QLabel(this), Text::XorpadToolActionLabel), action_combo_);
    options_form->addRow(localized(new QLabel(this), Text::XorpadToolOutputLabel), output_combo_);
    options_form->addRow(QString(), backup_check_);
    options_form->addRow(output_folder_label_, output_folder_row_);

    auto* idempotent_hint = localized(new QLabel(this), Text::XorpadToolIdempotentHint);
    idempotent_hint->setObjectName(QStringLiteral("muted"));
    idempotent_hint->setWordWrap(true);

    // 4. Progress, log and buttons
    progress_ = new QProgressBar(this);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(8);
    progress_->setValue(0);

    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    localized(log_, Text::XorpadToolLogPlaceholder, &QPlainTextEdit::setPlaceholderText);

    open_button_ = localized(new QPushButton(this), Text::CommonOpenFolder);
    stop_button_ = localized(new QPushButton(this), Text::CommonStop);
    start_button_ = localized(new QPushButton(this), Text::XorpadToolApply);
    start_button_->setObjectName(QStringLiteral("primaryButton"));
    start_button_->setDefault(true);
    auto* close_button = localized(new QPushButton(this), Text::CommonClose);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(open_button_);
    buttons->addStretch();
    buttons->addWidget(stop_button_);
    buttons->addWidget(start_button_);
    buttons->addWidget(close_button);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(section_title(Text::XorpadToolBanks, this));
    content->addLayout(mode_row);
    content->addWidget(files_panel_);
    content->addWidget(folder_panel_);
    content->addWidget(section_title(Text::XorpadToolKeySection, this));
    content->addLayout(key_form);
    content->addWidget(key_info_);
    content->addWidget(section_title(Text::XorpadToolOptions, this));
    content->addLayout(options_form);
    content->addWidget(idempotent_hint);
    content->addWidget(progress_);
    content->addWidget(text_block(log_, this), 1);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    install_title_bar(this, *outer);
    outer->addLayout(content, 1);
    remember_geometry(this, QStringLiteral("xorpad-tool"));

    populate_keys();
    update_source_mode();
    update_output_mode();
    update_key_state();
    update_file_controls();
    set_running(false);

    // Connections
    connect(files_mode_, &QRadioButton::toggled, this, &XorpadToolDialog::update_source_mode);
    connect(add_files_button_, &QPushButton::clicked, this, &XorpadToolDialog::choose_bank_files);
    connect(remove_files_button_, &QPushButton::clicked, this, &XorpadToolDialog::remove_selected_files);
    connect(clear_files_button_, &QPushButton::clicked, this, &XorpadToolDialog::clear_files);
    connect(files_list_, &QListWidget::itemSelectionChanged, this, &XorpadToolDialog::update_file_controls);
    connect(folder_edit_, &QLineEdit::textChanged, this, [this] {
        last_open_folder_.clear();
        update_open_button();
    });

    auto* del_shortcut = new QShortcut(QKeySequence::Delete, files_list_);
    del_shortcut->setContext(Qt::WidgetShortcut);
    connect(del_shortcut, &QShortcut::activated, this, &XorpadToolDialog::remove_selected_files);
    auto* back_shortcut = new QShortcut(QKeySequence(Qt::Key_Backspace), files_list_);
    back_shortcut->setContext(Qt::WidgetShortcut);
    connect(back_shortcut, &QShortcut::activated, this, &XorpadToolDialog::remove_selected_files);

    connect(key_combo_, &QComboBox::currentIndexChanged, this, &XorpadToolDialog::update_key_state);
    connect(key_file_edit_, &QLineEdit::textChanged, this, &XorpadToolDialog::update_key_state);
    connect(output_combo_, &QComboBox::currentIndexChanged, this, &XorpadToolDialog::update_output_mode);
    connect(output_folder_edit_, &QLineEdit::textChanged, this, [this] {
        last_open_folder_.clear();
        update_open_button();
    });

    connect(start_button_, &QPushButton::clicked, this, &XorpadToolDialog::start);
    connect(stop_button_, &QPushButton::clicked, this, &XorpadToolDialog::stop);
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    connect(open_button_, &QPushButton::clicked, this, [this] {
        const QString target = !last_open_folder_.isEmpty() && QDir(last_open_folder_).exists()
                                   ? last_open_folder_
                                   : (output_combo_->currentData().toBool() ? folder_edit_->text().trimmed()
                                                                            : output_folder_edit_->text().trimmed());
        if (!target.isEmpty() && QDir(target).exists()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(target));
        }
    });
    connect(&watcher_, &QFutureWatcherBase::finished, this, &XorpadToolDialog::finished);
    bind_ui_text(this, [this] {
        update_key_state();
        update_file_controls();
    });
}

XorpadToolDialog::~XorpadToolDialog() {
    stop_source_.request_stop();
    watcher_.waitForFinished();
}

QWidget* XorpadToolDialog::path_row(QLineEdit* edit, QPushButton*& browse_out, bool is_folder, const QString& kind,
                                    const QString& title, const QString& filter) {
    auto* row = new QWidget(this);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    browse_out = localized(new QPushButton(row), Text::CommonBrowse);
    layout->addWidget(edit, 1);
    layout->addWidget(browse_out);
    connect(browse_out, &QPushButton::clicked, this, [this, edit, is_folder, kind, title, filter] {
        const QString start = edit->text().isEmpty() ? last_folder(kind) : edit->text();
        const QString chosen = is_folder ? QFileDialog::getExistingDirectory(this, title, start)
                                         : QFileDialog::getOpenFileName(this, title, start, filter);
        if (!chosen.isEmpty()) {
            remember_folder(kind, chosen);
            edit->setText(QDir::toNativeSeparators(chosen));
        }
    });
    return row;
}

void XorpadToolDialog::populate_keys() {
    const QSignalBlocker blocker(key_combo_);
    key_combo_->clear();
    const QString saved = settings().value(kKeyIdKey).toString();
    int restore = 0;

    if (session_.workspace().has_xorpad()) {
        key_combo_->addItem(tx(Text::XorpadToolSessionKey), kSessionKeyId);
        key_combo_->setItemData(0, QString(), kKeyFileRole);
        if (saved == kSessionKeyId) {
            restore = 0;
        }
    }

    for (const auto& entry : list_xorpads()) {
        const int idx = key_combo_->count();
        key_combo_->addItem(icons::get(QStringLiteral("folder")), entry.name, entry.key);
        const QString path = qs(entry.file);
        key_combo_->setItemData(idx, path, kKeyFileRole);
        key_combo_->setItemData(idx, QDir::toNativeSeparators(path), Qt::ToolTipRole);
        if (entry.key == saved) {
            restore = idx;
        }
    }

    const int custom_idx = key_combo_->count();
    key_combo_->addItem(tx(Text::XorpadToolCustomFile), kCustomKeyId);
    key_combo_->setItemData(custom_idx, QString(), kKeyFileRole);
    if (saved == kCustomKeyId) {
        restore = custom_idx;
    }

    key_combo_->setCurrentIndex(restore);
}

void XorpadToolDialog::update_source_mode() {
    const bool use_files = files_mode_->isChecked();
    files_panel_->setVisible(use_files);
    folder_panel_->setVisible(!use_files);
    update_open_button();
}

void XorpadToolDialog::update_output_mode() {
    const bool in_place = output_combo_->currentData().toBool();
    backup_check_->setVisible(in_place);
    output_folder_label_->setVisible(!in_place);
    output_folder_row_->setVisible(!in_place);
    update_open_button();
}

void XorpadToolDialog::update_key_state() {
    const QString id = key_combo_->currentData(kKeyIdRole).toString();
    const bool is_custom = id == kCustomKeyId;
    key_file_label_->setVisible(is_custom);
    key_file_row_->setVisible(is_custom);

    QString error;
    const auto key = load_selected_key(error);
    if (!key) {
        key_info_->setText(error);
        key_info_->setStyleSheet(QStringLiteral("color: %1;").arg(colors::error().name()));
        return;
    }
    key_info_->setStyleSheet(QString());
    key_info_->setText(
        QStringLiteral("%1 · %2").arg(format_hex_preview(*key), tx(Text::XorpadBasesBytes).arg(key->size())));
}

void XorpadToolDialog::update_file_controls() {
    const bool has_items = files_list_->count() > 0;
    const bool has_selection = !files_list_->selectedItems().isEmpty();
    remove_files_button_->setEnabled(!running_ && has_selection);
    clear_files_button_->setEnabled(!running_ && has_items);
    files_count_->setText(tx(Text::XorpadToolFilesCount).arg(files_list_->count()));
}

void XorpadToolDialog::update_open_button() {
    const QString target = !last_open_folder_.isEmpty() && QDir(last_open_folder_).exists()
                               ? last_open_folder_
                               : (output_combo_->currentData().toBool() ? folder_edit_->text().trimmed()
                                                                        : output_folder_edit_->text().trimmed());
    open_button_->setEnabled(!target.isEmpty() && QDir(target).exists());
}

void XorpadToolDialog::add_bank_files(const QStringList& paths) {
    QSet<QString> existing;
    for (int i = 0; i < files_list_->count(); ++i) {
        existing.insert(normalized_path_key(files_list_->item(i)->data(Qt::UserRole).toString()));
    }
    for (const QString& raw : paths) {
        const QFileInfo info(raw);
        if (!info.isFile()) {
            continue;
        }
        const QString abs = QDir::cleanPath(info.absoluteFilePath());
        const QString key = normalized_path_key(abs);
        if (existing.contains(key)) {
            continue;
        }
        existing.insert(key);
        auto* item = new QListWidgetItem(info.fileName(), files_list_);
        item->setData(Qt::UserRole, abs);
        item->setToolTip(QDir::toNativeSeparators(abs));
    }
    update_file_controls();
}

void XorpadToolDialog::choose_bank_files() {
    const QStringList files =
        QFileDialog::getOpenFileNames(this, tx(Text::XorpadToolChooseBanks),
                                      last_folder(QStringLiteral("xorpad-tool-banks")), tx(Text::XorpadToolBankFiles));
    if (files.isEmpty()) {
        return;
    }
    remember_folder(QStringLiteral("xorpad-tool-banks"), files.front());
    add_bank_files(files);
}

void XorpadToolDialog::remove_selected_files() {
    if (running_) {
        return;
    }
    const auto selected = files_list_->selectedItems();
    for (QListWidgetItem* item : selected) {
        delete item;
    }
    update_file_controls();
}

void XorpadToolDialog::clear_files() {
    if (running_) {
        return;
    }
    files_list_->clear();
    update_file_controls();
}

std::optional<std::vector<std::uint8_t>> XorpadToolDialog::load_selected_key(QString& error_out) const {
    const QString id = key_combo_->currentData(kKeyIdRole).toString();
    std::vector<std::uint8_t> key;
    if (id == kSessionKeyId) {
        if (!session_.workspace().has_xorpad()) {
            error_out = tx(Text::XorpadToolKeyNotSelected);
            return std::nullopt;
        }
        key = *session_.workspace().bank_options().xorpad;
    } else {
        const QString file =
            id == kCustomKeyId ? key_file_edit_->text().trimmed() : key_combo_->currentData(kKeyFileRole).toString();
        if (file.isEmpty()) {
            error_out = tx(Text::XorpadToolKeyNotSelected);
            return std::nullopt;
        }
        try {
            key = wq::read_bytes(to_path(file));
        } catch (const std::exception& e) {
            error_out = tx(Text::XorpadToolKeyReadError).arg(qs(e.what()));
            return std::nullopt;
        }
    }

    const auto error = wq::validate_xorpad(key);
    if (error != wq::XorpadKeyError::None) {
        error_out = key_error_text(error);
        return std::nullopt;
    }
    return key;
}

void XorpadToolDialog::save_settings() const {
    auto& s = settings();
    s.setValue(kSourceModeKey, files_mode_->isChecked() ? QStringLiteral("files") : QStringLiteral("folder"));
    s.setValue(kFolderKey, folder_edit_->text().trimmed());
    s.setValue(kRecursiveKey, recursive_check_->isChecked());
    s.setValue(kKeyIdKey, key_combo_->currentData(kKeyIdRole).toString());
    s.setValue(kCustomKeyFileKey, key_file_edit_->text().trimmed());
    s.setValue(kActionKey, action_combo_->currentData().toInt());
    s.setValue(kInPlaceKey, output_combo_->currentData().toBool());
    s.setValue(kBackupKey, backup_check_->isChecked());
    s.setValue(kOutputFolderKey, output_folder_edit_->text().trimmed());
}

void XorpadToolDialog::start() {
    const bool use_files = files_mode_->isChecked();
    const QString folder = folder_edit_->text().trimmed();
    const bool in_place = output_combo_->currentData().toBool();
    const QString output = in_place ? QString() : output_folder_edit_->text().trimmed();

    std::vector<std::filesystem::path> selected_files;
    if (use_files) {
        if (files_list_->count() == 0) {
            log(tx(Text::XorpadToolSelectBanks));
            return;
        }
        selected_files.reserve(static_cast<std::size_t>(files_list_->count()));
        for (int i = 0; i < files_list_->count(); ++i) {
            selected_files.push_back(to_path(files_list_->item(i)->data(Qt::UserRole).toString()));
        }
    } else if (folder.isEmpty() || !QDir(folder).exists()) {
        log(tx(Text::XorpadToolSelectFolder));
        return;
    }

    if (!in_place && output.isEmpty()) {
        log(tx(Text::XorpadToolSelectOutputFolder));
        return;
    }

    QString key_error;
    auto key = load_selected_key(key_error);
    if (!key) {
        log(key_error);
        return;
    }

    save_settings();
    last_open_folder_ = in_place ? (use_files ? QString() : folder) : output;

    const auto action = static_cast<wq::XorpadAction>(action_combo_->currentData().toInt());
    const wq::XorpadApplyOptions options{action, in_place && backup_check_->isChecked()};
    const bool recursive = recursive_check_->isChecked();
    const auto folder_path = to_path(folder);
    const auto output_path = to_path(output);

    log_->clear();
    progress_->setRange(0, 0);
    stop_source_ = std::stop_source();
    set_running(true);
    const std::stop_token token = stop_source_.get_token();
    const QString action_text =
        tx(action == wq::XorpadAction::Encrypt ? Text::XorpadToolEncrypt : Text::XorpadToolDecrypt);

    watcher_.setFuture(
        QtConcurrent::run([this, use_files, selected_files = std::move(selected_files), folder_path, recursive,
                           output_path, key = std::move(*key), options, token, action_text]() mutable -> Result {
            try {
                const auto jobs = use_files ? wq::plan_xorpad_files(selected_files, output_path)
                                            : wq::plan_xorpad_folder(folder_path, recursive, output_path);
                QMetaObject::invokeMethod(
                    this,
                    [this, action_text, count = jobs.size()] {
                        if (count > 0) {
                            log(tx(Text::XorpadToolStarting).arg(action_text).arg(count));
                        }
                    },
                    Qt::QueuedConnection);
                if (jobs.empty()) {
                    return wq::XorpadReport{};
                }
                return wq::apply_xorpad(
                    jobs, key, options,
                    [bar = progress_](std::size_t done, std::size_t total) {
                        QMetaObject::invokeMethod(
                            bar,
                            [bar, done, total] {
                                bar->setRange(0, static_cast<int>(total));
                                bar->setValue(static_cast<int>(done));
                            },
                            Qt::QueuedConnection);
                    },
                    token);
            } catch (const std::exception& e) {
                return std::string(e.what());
            }
        }));
}

void XorpadToolDialog::stop() {
    stop_source_.request_stop();
    stop_button_->setEnabled(false);
    log(tx(Text::CommonStoppingTheFilesAlreadyInWork));
}

void XorpadToolDialog::finished() {
    set_running(false);
    if (close_when_done_) {
        close();
        return;
    }
    const Result result = watcher_.result();
    if (const auto* error = std::get_if<std::string>(&result)) {
        progress_->setRange(0, 1);
        progress_->setValue(0);
        log(tx(Text::XorpadToolError).arg(qs(*error)));
        return;
    }
    const auto& report = std::get<wq::XorpadReport>(result);
    if (report.processed + report.skipped + report.failures.size() == 0 && !report.cancelled) {
        progress_->setRange(0, 1);
        progress_->setValue(0);
        log(tx(Text::XorpadToolNoBanksFound));
        return;
    }
    int shown = 0;
    for (const auto& failure : report.failures) {
        if (++shown > kMaxFailuresShown) {
            log(tx(Text::XorpadToolAndMoreErrors).arg(report.failures.size() - kMaxFailuresShown));
            break;
        }
        log(tx(Text::XorpadToolFileFailed)
                .arg(QDir::toNativeSeparators(qs(failure.source)), failure_reason_text(failure)));
    }
    log(tx(Text::XorpadToolSummary)
            .arg(report.cancelled ? tx(Text::CommonStopped) : QString())
            .arg(report.processed)
            .arg(report.skipped)
            .arg(report.failures.size()));
    update_open_button();
}

void XorpadToolDialog::set_running(bool running) {
    running_ = running;
    files_mode_->setEnabled(!running);
    folder_mode_->setEnabled(!running);
    files_list_->setEnabled(!running);
    add_files_button_->setEnabled(!running);
    folder_edit_->setEnabled(!running);
    folder_browse_->setEnabled(!running);
    recursive_check_->setEnabled(!running);
    key_combo_->setEnabled(!running);
    key_file_edit_->setEnabled(!running);
    key_file_browse_->setEnabled(!running);
    action_combo_->setEnabled(!running);
    output_combo_->setEnabled(!running);
    backup_check_->setEnabled(!running);
    output_folder_edit_->setEnabled(!running);
    output_folder_browse_->setEnabled(!running);
    start_button_->setEnabled(!running);
    stop_button_->setEnabled(running);
    update_file_controls();
    update_open_button();
}

void XorpadToolDialog::log(const QString& line) {
    log_->appendPlainText(line);
}

void XorpadToolDialog::dragEnterEvent(QDragEnterEvent* event) {
    if (!running_ && event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void XorpadToolDialog::dropEvent(QDropEvent* event) {
    if (running_) {
        return;
    }
    const auto urls = event->mimeData()->urls();
    QStringList dirs;
    QStringList banks;
    for (const QUrl& url : urls) {
        if (!url.isLocalFile()) {
            continue;
        }
        const QString path = url.toLocalFile();
        const QFileInfo info(path);
        if (info.isDir()) {
            dirs.append(QDir::toNativeSeparators(QDir::cleanPath(info.absoluteFilePath())));
        } else if (wq::is_bank_file(to_path(path))) {
            banks.append(path);
        }
    }
    if (dirs.size() == 1 && banks.isEmpty()) {
        folder_mode_->setChecked(true);
        folder_edit_->setText(dirs.front());
    } else if (!banks.isEmpty()) {
        files_mode_->setChecked(true);
        add_bank_files(banks);
    }
    event->acceptProposedAction();
}

void XorpadToolDialog::closeEvent(QCloseEvent* event) {
    if (watcher_.isRunning()) {
        close_when_done_ = true;
        stop();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void XorpadToolDialog::reject() {
    if (watcher_.isRunning()) {
        close_when_done_ = true;
        stop();
        return;
    }
    QDialog::reject();
}

}  // namespace wq::gui
