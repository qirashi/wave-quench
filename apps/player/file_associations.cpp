#include "file_associations.h"

#ifdef _WIN32

#include "blocks.h"
#include "format_icons.h"
#include "gui_text.h"
#include "style.h"

#include <QAbstractItemView>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

// clang-format off
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
// clang-format on

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wq::player {
namespace {

using Microsoft::WRL::ComPtr;
using wq::gui::Text;
using wq::gui::tx;

constexpr const wchar_t* kAppName = L"Wave Quench Player";
constexpr const wchar_t* kAppDescription = L"Wave Quench audio player";
constexpr const wchar_t* kAppExeKey = L"Software\\Classes\\Applications\\wave-quench-player.exe";
constexpr const wchar_t* kGenericProgId = L"Applications\\wave-quench-player.exe";
constexpr const wchar_t* kCapabilitiesKey = L"Software\\WaveQuench\\WaveQuenchPlayer\\Capabilities";
constexpr const wchar_t* kRegisteredAppsKey = L"Software\\RegisteredApplications";
constexpr const wchar_t* kRegisteredAppValue = L"WaveQuenchPlayer";

constexpr int kColType = 0;
constexpr int kColUser = 1;
constexpr int kColAllUsers = 2;
constexpr int kColStatus = 3;
constexpr int kRowHeight = 34;

class ComScope {
public:
    ComScope() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~ComScope() {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;

private:
    HRESULT result_;
};

struct CoTaskFree {
    void operator()(wchar_t* text) const noexcept { CoTaskMemFree(text); }
};

class ActivateRefreshFilter final : public QObject {
public:
    ActivateRefreshFilter(std::function<void()> callback, QObject* parent)
        : QObject(parent), callback_(std::move(callback)) {}

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::WindowActivate) {
            callback_();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    std::function<void()> callback_;
};

enum class AssocStatus { Default, GenericIcon, OtherApp, NotRegistered };

bool is_process_elevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD size = sizeof(elevation);
    const bool ok = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) != FALSE;
    CloseHandle(token);
    return ok && elevation.TokenIsElevated != 0;
}

QString current_username() {
    wchar_t buf[256]{};
    DWORD len = static_cast<DWORD>(std::size(buf));
    if (GetUserNameW(buf, &len) && len > 1) {
        return QString::fromWCharArray(buf, static_cast<int>(len - 1));
    }
    return tx(Text::PlayerFileAssociationsCurrentUserFallback);
}

std::wstring to_wide(const QString& text) {
    return text.toStdWString();
}

std::wstring dot_ext_wide(std::string_view ext) {
    return to_wide(QLatin1Char('.') + QString::fromUtf8(ext.data(), static_cast<qsizetype>(ext.size())));
}

std::wstring exe_native_path() {
    return to_wide(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()));
}

bool equals_icase(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

LONG write_sz(HKEY root, const std::wstring& subkey, const wchar_t* value_name, const std::wstring& data) {
    HKEY key = nullptr;
    LONG rc = RegCreateKeyExW(root, subkey.c_str(), 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key,
                              nullptr);
    if (rc != ERROR_SUCCESS) {
        return rc;
    }
    const DWORD bytes = static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t));
    rc = RegSetValueExW(key, value_name, 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()), bytes);
    RegCloseKey(key);
    return rc;
}

void delete_value(HKEY root, const std::wstring& subkey, const wchar_t* value_name) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_SET_VALUE, &key) == ERROR_SUCCESS) {
        RegDeleteValueW(key, value_name);
        RegCloseKey(key);
    }
}

void delete_tree(HKEY root, const std::wstring& subkey) {
    RegDeleteTreeW(root, subkey.c_str());
}

bool key_exists(HKEY root, const std::wstring& subkey) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS) {
        RegCloseKey(key);
        return true;
    }
    return false;
}

bool read_sz(HKEY root, const std::wstring& subkey, const wchar_t* value_name, std::wstring& out) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, subkey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG rc = RegQueryValueExW(key, value_name, nullptr, &type, nullptr, &size);
    if (rc != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t)) {
        RegCloseKey(key);
        return false;
    }
    std::wstring buffer(size / sizeof(wchar_t), L'\0');
    rc = RegQueryValueExW(key, value_name, nullptr, &type, reinterpret_cast<BYTE*>(buffer.data()), &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        return false;
    }
    while (!buffer.empty() && buffer.back() == L'\0') {
        buffer.pop_back();
    }
    out = std::move(buffer);
    return true;
}

bool is_registered_in_root(HKEY root, const FormatIconInfo& info) {
    const std::wstring prog_id = to_wide(QString::fromLatin1(info.prog_id));
    return key_exists(root, L"Software\\Classes\\" + prog_id);
}

AssocStatus query_format_status(const FormatIconInfo& info, IApplicationAssociationRegistration* reg) {
    const std::wstring prog_id = to_wide(QString::fromLatin1(info.prog_id));
    const std::wstring dot_ext = dot_ext_wide(info.extension);
    const bool registered =
        is_registered_in_root(HKEY_CURRENT_USER, info) || is_registered_in_root(HKEY_LOCAL_MACHINE, info);

    std::wstring current;
    bool have_current = false;
    if (reg) {
        wchar_t* raw = nullptr;
        if (SUCCEEDED(reg->QueryCurrentDefault(dot_ext.c_str(), AT_FILEEXTENSION, AL_EFFECTIVE, &raw)) && raw) {
            const std::unique_ptr<wchar_t, CoTaskFree> owner(raw);
            current = raw;
            have_current = true;
        }
    }
    if (!have_current) {
        const std::wstring uc_path =
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" + dot_ext + L"\\UserChoice";
        have_current = read_sz(HKEY_CURRENT_USER, uc_path, L"ProgId", current);
    }
    if (!have_current) {
        have_current = read_sz(HKEY_CURRENT_USER, L"Software\\Classes\\" + dot_ext, nullptr, current);
    }
    if (!have_current) {
        have_current = read_sz(HKEY_LOCAL_MACHINE, L"Software\\Classes\\" + dot_ext, nullptr, current);
    }

    if (have_current) {
        if (equals_icase(current, prog_id)) {
            return AssocStatus::Default;
        }
        if (equals_icase(current, kGenericProgId)) {
            return AssocStatus::GenericIcon;
        }
    }
    return registered ? AssocStatus::OtherApp : AssocStatus::NotRegistered;
}

LONG register_app_metadata(HKEY root, const std::wstring& exe) {
    const std::wstring command = L"\"" + exe + L"\" \"%1\"";
    const std::wstring app_icon = exe + L",-1";

    LONG rc = write_sz(root, kAppExeKey, L"FriendlyAppName", kAppName);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, std::wstring(kAppExeKey) + L"\\DefaultIcon", nullptr, app_icon);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, std::wstring(kAppExeKey) + L"\\shell\\open\\command", nullptr, command);
    if (rc != ERROR_SUCCESS)
        return rc;
    // Remove SupportedTypes so Windows assigns our per-format WaveQuenchPlayer.<ext>
    // ProgIDs (unique 201..211 icons) instead of generic Applications\wave-quench-player.exe.
    delete_tree(root, std::wstring(kAppExeKey) + L"\\SupportedTypes");

    rc = write_sz(root, kCapabilitiesKey, L"ApplicationName", kAppName);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, kCapabilitiesKey, L"ApplicationDescription", kAppDescription);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, kCapabilitiesKey, L"ApplicationIcon", app_icon);
    if (rc != ERROR_SUCCESS)
        return rc;
    return write_sz(root, kRegisteredAppsKey, kRegisteredAppValue, kCapabilitiesKey);
}

LONG register_single_format(HKEY root, const FormatIconInfo& info, const std::wstring& exe) {
    const std::wstring command = L"\"" + exe + L"\" \"%1\"";
    const std::wstring app_icon = exe + L",-1";
    const std::wstring prog_id = to_wide(QString::fromLatin1(info.prog_id));
    const std::wstring prog_key = L"Software\\Classes\\" + prog_id;
    const std::wstring desc = to_wide(QString::fromLatin1(info.description));
    const std::wstring icon = exe + L",-" + std::to_wstring(info.resource_id);
    const std::wstring dot_ext = dot_ext_wide(info.extension);
    const std::wstring ext_key = L"Software\\Classes\\" + dot_ext;

    LONG rc = write_sz(root, prog_key, nullptr, desc);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, prog_key + L"\\DefaultIcon", nullptr, icon);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, prog_key + L"\\shell\\open\\command", nullptr, command);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, prog_key + L"\\Application", L"ApplicationName", kAppName);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, prog_key + L"\\Application", L"ApplicationIcon", app_icon);
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, ext_key + L"\\OpenWithProgids", prog_id.c_str(), L"");
    if (rc != ERROR_SUCCESS)
        return rc;
    rc = write_sz(root, std::wstring(kCapabilitiesKey) + L"\\FileAssociations", dot_ext.c_str(), prog_id);
    if (rc != ERROR_SUCCESS)
        return rc;

    return write_sz(root, ext_key, nullptr, prog_id);
}

void unregister_format(HKEY root, const FormatIconInfo& info) {
    const std::wstring prog_id = to_wide(QString::fromLatin1(info.prog_id));
    const std::wstring dot_ext = dot_ext_wide(info.extension);
    const std::wstring ext_key = L"Software\\Classes\\" + dot_ext;

    delete_tree(root, L"Software\\Classes\\" + prog_id);
    delete_value(root, ext_key + L"\\OpenWithProgids", prog_id.c_str());
    delete_value(root, std::wstring(kCapabilitiesKey) + L"\\FileAssociations", dot_ext.c_str());
    delete_value(root, std::wstring(kAppExeKey) + L"\\SupportedTypes", dot_ext.c_str());

    std::wstring current_default;
    if (read_sz(root, ext_key, nullptr, current_default) && current_default == prog_id) {
        delete_value(root, ext_key, nullptr);
    }
}

LONG apply_for_root(HKEY root, const std::vector<bool>& selected, const std::wstring& exe) {
    bool any_selected = false;
    for (bool flag : selected) {
        any_selected = any_selected || flag;
    }

    if (any_selected) {
        const LONG rc = register_app_metadata(root, exe);
        if (rc != ERROR_SUCCESS) {
            return rc;
        }
    }

    for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
        if (!selected[i]) {
            unregister_format(root, kFormatIcons[i]);
            continue;
        }
        const LONG rc = register_single_format(root, kFormatIcons[i], exe);
        if (rc != ERROR_SUCCESS) {
            return rc;
        }
    }

    if (!any_selected) {
        delete_value(root, kRegisteredAppsKey, kRegisteredAppValue);
        delete_tree(root, L"Software\\WaveQuench\\WaveQuenchPlayer");
        delete_tree(root, kAppExeKey);
    }
    return ERROR_SUCCESS;
}

void remove_for_root(HKEY root) {
    for (const auto& info : kFormatIcons) {
        unregister_format(root, info);
    }
    delete_value(root, kRegisteredAppsKey, kRegisteredAppValue);
    delete_tree(root, L"Software\\WaveQuench\\WaveQuenchPlayer");
    delete_tree(root, kAppExeKey);
}

void launch_windows_default_apps_ui(bool machine_scope) {
    const wchar_t* uri = machine_scope ? L"ms-settings:defaultapps?registeredAppMachine=WaveQuenchPlayer"
                                       : L"ms-settings:defaultapps?registeredAppUser=WaveQuenchPlayer";
    const auto deep_res =
        reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL));
    if (deep_res > 32) {
        return;
    }
    ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
}

void open_windows_picker_for_format(HWND owner, const FormatIconInfo& info, bool register_machine) {
    const std::wstring exe = exe_native_path();
    register_app_metadata(HKEY_CURRENT_USER, exe);
    register_single_format(HKEY_CURRENT_USER, info, exe);
    if (register_machine) {
        register_app_metadata(HKEY_LOCAL_MACHINE, exe);
        register_single_format(HKEY_LOCAL_MACHINE, info, exe);
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);

    const std::wstring dot_ext = dot_ext_wide(info.extension);
    OPENASINFO open_info{};
    open_info.pcszFile = dot_ext.c_str();
    open_info.pcszClass = nullptr;
    open_info.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_REGISTER_EXT | OAIF_FORCE_REGISTRATION;
    SHOpenWithDialog(owner, &open_info);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

QString status_tooltip(AssocStatus status) {
    switch (status) {
        case AssocStatus::Default: return tx(Text::PlayerFileAssociationsStatusDefault);
        case AssocStatus::GenericIcon: return tx(Text::PlayerFileAssociationsStatusGenericIcon);
        case AssocStatus::OtherApp: return tx(Text::PlayerFileAssociationsStatusOtherApp);
        case AssocStatus::NotRegistered: return tx(Text::PlayerFileAssociationsStatusNotRegistered);
    }
    return {};
}

bool all_checked(const std::vector<bool>& vec) {
    for (bool v : vec) {
        if (!v)
            return false;
    }
    return !vec.empty();
}

}  // namespace

void show_file_associations_dialog(QWidget* parent) {
    const ComScope com;
    const bool elevated = is_process_elevated();
    const QString user_name = current_username();
    ComPtr<IApplicationAssociationRegistration> assoc_reg;
    CoCreateInstance(CLSID_ApplicationAssociationRegistration, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&assoc_reg));

    QDialog dialog(parent);
    dialog.setWindowTitle(tx(Text::PlayerFileAssociationsTitle));
    dialog.setWindowIcon(QIcon(QStringLiteral(":/player/WaveQuenchPlayer.ico")));
    dialog.setMinimumWidth(680);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(16, 12, 16, 14);
    layout->setSpacing(10);

    auto* hint = new QLabel(tx(Text::PlayerFileAssociationsHint), &dialog);
    hint->setWordWrap(true);
    hint->setObjectName(QStringLiteral("muted"));
    layout->addWidget(hint);

    std::vector<bool> saved_user(kFormatIcons.size(), false);
    std::vector<bool> saved_machine(kFormatIcons.size(), false);
    for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
        saved_user[i] = is_registered_in_root(HKEY_CURRENT_USER, kFormatIcons[i]);
        saved_machine[i] = is_registered_in_root(HKEY_LOCAL_MACHINE, kFormatIcons[i]);
    }
    std::vector<bool> staged_user = saved_user;
    std::vector<bool> staged_machine = saved_machine;

    // Top quick-action bar matching 7-Zip's column "+" toggles + Windows Settings shortcut.
    auto* top_bar = new QHBoxLayout;
    top_bar->setSpacing(8);
    auto* toggle_user_btn = new QPushButton(QStringLiteral("+ %1").arg(user_name), &dialog);
    toggle_user_btn->setAutoDefault(false);
    top_bar->addWidget(toggle_user_btn);

    QPushButton* toggle_machine_btn = nullptr;
    if (elevated) {
        toggle_machine_btn =
            new QPushButton(QStringLiteral("+ %1").arg(tx(Text::PlayerFileAssociationsColAllUsers)), &dialog);
        toggle_machine_btn->setAutoDefault(false);
        top_bar->addWidget(toggle_machine_btn);
    } else {
        auto* admin_btn = new QPushButton(tx(Text::PlayerFileAssociationsRunAsAdmin), &dialog);
        admin_btn->setAutoDefault(false);
        top_bar->addWidget(admin_btn);
        QObject::connect(admin_btn, &QPushButton::clicked, &dialog, [&dialog] {
            const std::wstring exe = exe_native_path();
            ShellExecuteW(reinterpret_cast<HWND>(dialog.winId()), L"runas", exe.c_str(), L"--associations", nullptr,
                          SW_SHOWNORMAL);
        });
    }

    top_bar->addStretch();
    auto* windows_btn = new QPushButton(tx(Text::PlayerFileAssociationsOpenDefaultApps), &dialog);
    windows_btn->setAutoDefault(false);
    top_bar->addWidget(windows_btn);
    layout->addLayout(top_bar);

    // 7-Zip-style 2-column table (Current user HKCU + All users HKLM) with live Windows column.
    auto* table = new QTableWidget(static_cast<int>(kFormatIcons.size()), 4, &dialog);
    table->setHorizontalHeaderLabels({
        tx(Text::PlayerFileAssociationsColType),
        user_name,
        tx(Text::PlayerFileAssociationsColAllUsers),
        tx(Text::PlayerFileAssociationsColStatus),
    });
    table->verticalHeader()->hide();
    table->verticalHeader()->setDefaultSectionSize(kRowHeight);
    table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table->setShowGrid(false);
    table->setAlternatingRowColors(false);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setFocusPolicy(Qt::NoFocus);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->setIconSize(QSize(24, 24));
    table->setCursor(Qt::PointingHandCursor);

    auto* header = table->horizontalHeader();
    header->setHighlightSections(false);
    header->setDefaultAlignment(Qt::AlignCenter);
    header->setSectionResizeMode(kColType, QHeaderView::Fixed);
    header->setSectionResizeMode(kColUser, QHeaderView::Stretch);
    header->setSectionResizeMode(kColAllUsers, QHeaderView::Stretch);
    header->setSectionResizeMode(kColStatus, QHeaderView::Fixed);
    table->setColumnWidth(kColType, 108);
    table->setColumnWidth(kColStatus, 148);

    std::vector<AssocStatus> effective(kFormatIcons.size(), AssocStatus::NotRegistered);

    for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
        const auto& info = kFormatIcons[i];
        const int row = static_cast<int>(i);
        const QString ext_label = QStringLiteral(".%1").arg(
            QString::fromUtf8(info.extension.data(), static_cast<qsizetype>(info.extension.size())));

        auto* type_item = new QTableWidgetItem(format_icon_for_ext(info.extension), ext_label);
        type_item->setToolTip(QString::fromLatin1(info.description));
        type_item->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        table->setItem(row, kColType, type_item);

        auto* user_item = new QTableWidgetItem;
        user_item->setTextAlignment(Qt::AlignCenter);
        table->setItem(row, kColUser, user_item);

        auto* machine_item = new QTableWidgetItem;
        machine_item->setTextAlignment(Qt::AlignCenter);
        if (!elevated) {
            machine_item->setToolTip(tx(Text::PlayerFileAssociationsNeedAdminTip));
        }
        table->setItem(row, kColAllUsers, machine_item);
    }

    // Fit all 11 rows cleanly without vertical scrolling.
    const int header_h = table->horizontalHeader()->sizeHint().height();
    table->setFixedHeight(std::max(header_h, 28) + kRowHeight * static_cast<int>(kFormatIcons.size()) + 4);
    layout->addWidget(wq::gui::list_block(table, &dialog));

    auto* summary = new QLabel(&dialog);
    summary->setWordWrap(true);
    summary->setObjectName(QStringLiteral("muted"));
    layout->addWidget(summary);

    const auto update_toggle_labels = [toggle_user_btn, toggle_machine_btn, &user_name, &staged_user, &staged_machine] {
        toggle_user_btn->setText(
            QStringLiteral("%1 %2").arg(all_checked(staged_user) ? QChar(u'\u2212') : QChar(u'+'), user_name));
        if (toggle_machine_btn) {
            toggle_machine_btn->setText(
                QStringLiteral("%1 %2").arg(all_checked(staged_machine) ? QChar(u'\u2212') : QChar(u'+'),
                                            tx(Text::PlayerFileAssociationsColAllUsers)));
        }
    };

    const auto update_row_visual = [table, elevated, &saved_user, &saved_machine, &staged_user, &staged_machine,
                                    &effective](std::size_t i) {
        const int row = static_cast<int>(i);
        const auto style_cell = [&](int col, bool staged, bool saved, bool editable) {
            auto* item = table->item(row, col);
            item->setText(staged ? QString::fromWCharArray(kAppName) : QStringLiteral("\u2014"));
            QFont f = item->font();
            const bool dirty = staged != saved;
            f.setBold(dirty);
            item->setFont(f);
            if (!editable && !dirty) {
                item->setForeground(wq::gui::colors::muted());
            } else if (dirty) {
                item->setForeground(wq::gui::colors::modified());
            } else if (staged) {
                item->setForeground(effective[i] == AssocStatus::Default ? wq::gui::colors::added()
                                                                         : wq::gui::colors::text());
            } else {
                item->setForeground(wq::gui::colors::muted());
            }
        };
        style_cell(kColUser, staged_user[i], saved_user[i], true);
        style_cell(kColAllUsers, staged_machine[i], saved_machine[i], elevated);
    };

    std::function<void()> refresh_windows_column;
    refresh_windows_column = [table, &dialog, &effective, &saved_user, &saved_machine, &staged_user, &staged_machine,
                              elevated, update_row_visual, &refresh_windows_column, reg = assoc_reg.Get()] {
        for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
            effective[i] = query_format_status(kFormatIcons[i], reg);
            const int row = static_cast<int>(i);
            auto* cell = new QWidget(table);
            auto* cell_layout = new QHBoxLayout(cell);
            cell_layout->setContentsMargins(6, 2, 6, 2);
            cell_layout->setAlignment(Qt::AlignCenter);

            if (effective[i] == AssocStatus::Default) {
                auto* ok_label = new QLabel(tx(Text::PlayerFileAssociationsStatusDefault), cell);
                ok_label->setStyleSheet(
                    QStringLiteral("color: %1; font-weight: 600;").arg(wq::gui::colors::added().name()));
                ok_label->setToolTip(status_tooltip(effective[i]));
                cell_layout->addWidget(ok_label);
            } else {
                auto* assign_btn = new QPushButton(tx(Text::PlayerFileAssociationsChooseInWindows), cell);
                assign_btn->setAutoDefault(false);
                assign_btn->setCursor(Qt::PointingHandCursor);
                assign_btn->setToolTip(status_tooltip(effective[i]));
                assign_btn->setFixedHeight(24);
                if (effective[i] == AssocStatus::GenericIcon) {
                    const QColor warn = wq::gui::colors::modified();
                    assign_btn->setStyleSheet(QStringLiteral("color: %1; border-color: %1;").arg(warn.name()));
                }
                QObject::connect(assign_btn, &QPushButton::clicked, &dialog,
                                 [i, &dialog, &saved_user, &saved_machine, &staged_user, &staged_machine, elevated,
                                  &refresh_windows_column] {
                                     staged_user[i] = true;
                                     saved_user[i] = true;
                                     if (elevated) {
                                         staged_machine[i] = true;
                                         saved_machine[i] = true;
                                     }
                                     open_windows_picker_for_format(reinterpret_cast<HWND>(dialog.winId()),
                                                                    kFormatIcons[i], elevated);
                                     refresh_windows_column();
                                 });
                cell_layout->addWidget(assign_btn);
            }
            table->setCellWidget(row, kColStatus, cell);
            update_row_visual(i);
        }
    };

    const auto refresh_all_from_registry = [&saved_user, &saved_machine, &staged_user, &staged_machine,
                                            &refresh_windows_column, update_toggle_labels] {
        for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
            const bool cur_u = is_registered_in_root(HKEY_CURRENT_USER, kFormatIcons[i]);
            const bool cur_m = is_registered_in_root(HKEY_LOCAL_MACHINE, kFormatIcons[i]);
            if (staged_user[i] == saved_user[i]) {
                staged_user[i] = cur_u;
            }
            saved_user[i] = cur_u;
            if (staged_machine[i] == saved_machine[i]) {
                staged_machine[i] = cur_m;
            }
            saved_machine[i] = cur_m;
        }
        refresh_windows_column();
        update_toggle_labels();
    };

    QObject::connect(
        table, &QTableWidget::cellClicked, &dialog,
        [elevated, &staged_user, &staged_machine, update_row_visual, update_toggle_labels](int row, int col) {
            if (row < 0 || static_cast<std::size_t>(row) >= kFormatIcons.size()) {
                return;
            }
            const auto idx = static_cast<std::size_t>(row);
            if (col == kColUser) {
                staged_user[idx] = !staged_user[idx];
                update_row_visual(idx);
                update_toggle_labels();
            } else if (col == kColAllUsers && elevated) {
                staged_machine[idx] = !staged_machine[idx];
                update_row_visual(idx);
                update_toggle_labels();
            }
        });

    QObject::connect(toggle_user_btn, &QPushButton::clicked, &dialog,
                     [&staged_user, update_row_visual, update_toggle_labels] {
                         const bool next = !all_checked(staged_user);
                         for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
                             staged_user[i] = next;
                             update_row_visual(i);
                         }
                         update_toggle_labels();
                     });

    if (toggle_machine_btn) {
        QObject::connect(toggle_machine_btn, &QPushButton::clicked, &dialog,
                         [&staged_machine, update_row_visual, update_toggle_labels] {
                             const bool next = !all_checked(staged_machine);
                             for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
                                 staged_machine[i] = next;
                                 update_row_visual(i);
                             }
                             update_toggle_labels();
                         });
    }

    const auto apply_changes = [elevated, summary, &saved_user, &saved_machine, &staged_user, &staged_machine,
                                &refresh_windows_column, &effective] {
        const std::wstring exe = exe_native_path();
        LONG rc = apply_for_root(HKEY_CURRENT_USER, staged_user, exe);
        if (rc == ERROR_SUCCESS && elevated) {
            rc = apply_for_root(HKEY_LOCAL_MACHINE, staged_machine, exe);
        }
        if (rc != ERROR_SUCCESS) {
            summary->setStyleSheet(QStringLiteral("color: %1;").arg(wq::gui::colors::error().name()));
            summary->setText(tx(Text::PlayerFileAssociationsError).arg(static_cast<qulonglong>(rc)));
            return false;
        }
        saved_user = staged_user;
        if (elevated) {
            saved_machine = staged_machine;
        }
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        refresh_windows_column();

        int selected_count = 0;
        int active_count = 0;
        for (std::size_t i = 0; i < kFormatIcons.size(); ++i) {
            if (!saved_user[i] && !saved_machine[i]) {
                continue;
            }
            ++selected_count;
            if (effective[i] == AssocStatus::Default) {
                ++active_count;
            }
        }
        summary->setStyleSheet(QString());
        if (selected_count == 0) {
            summary->setText(tx(Text::PlayerFileAssociationsRemoved));
        } else if (active_count < selected_count) {
            summary->setText(tx(Text::PlayerFileAssociationsPartialHint)
                                 .arg(selected_count)
                                 .arg(active_count)
                                 .arg(selected_count - active_count));
        } else {
            summary->setText(tx(Text::PlayerFileAssociationsApplied).arg(selected_count));
        }
        return true;
    };

    // Bottom button bar (7-Zip-style: Remove all on left; OK, Cancel, Apply on right).
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto* remove_btn = new QPushButton(tx(Text::PlayerFileAssociationsRemoveAll), &dialog);
    auto* ok_btn = new QPushButton(tx(Text::PlayerFileAssociationsOk), &dialog);
    auto* cancel_btn = new QPushButton(tx(Text::CommonCancel), &dialog);
    auto* apply_btn = new QPushButton(tx(Text::PlayerFileAssociationsApply), &dialog);
    apply_btn->setObjectName(QStringLiteral("primaryButton"));
    remove_btn->setAutoDefault(false);
    ok_btn->setAutoDefault(false);
    cancel_btn->setAutoDefault(false);
    buttons->addWidget(remove_btn);
    buttons->addStretch();
    buttons->addWidget(ok_btn);
    buttons->addWidget(cancel_btn);
    buttons->addWidget(apply_btn);
    layout->addLayout(buttons);

    QObject::connect(windows_btn, &QPushButton::clicked, &dialog, [elevated, apply_changes] {
        apply_changes();
        launch_windows_default_apps_ui(elevated);
    });

    QObject::connect(remove_btn, &QPushButton::clicked, &dialog,
                     [elevated, summary, &saved_user, &saved_machine, &staged_user, &staged_machine,
                      &refresh_windows_column, update_toggle_labels] {
                         remove_for_root(HKEY_CURRENT_USER);
                         if (elevated) {
                             remove_for_root(HKEY_LOCAL_MACHINE);
                         }
                         SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
                         std::fill(saved_user.begin(), saved_user.end(), false);
                         std::fill(staged_user.begin(), staged_user.end(), false);
                         if (elevated) {
                             std::fill(saved_machine.begin(), saved_machine.end(), false);
                             std::fill(staged_machine.begin(), staged_machine.end(), false);
                         }
                         refresh_windows_column();
                         update_toggle_labels();
                         summary->setStyleSheet(QString());
                         summary->setText(tx(Text::PlayerFileAssociationsRemoved));
                     });

    QObject::connect(apply_btn, &QPushButton::clicked, &dialog, [apply_changes] { apply_changes(); });
    QObject::connect(ok_btn, &QPushButton::clicked, &dialog, [&dialog, apply_changes] {
        if (apply_changes()) {
            dialog.accept();
        }
    });
    QObject::connect(cancel_btn, &QPushButton::clicked, &dialog, &QDialog::reject);

    dialog.installEventFilter(new ActivateRefreshFilter(refresh_all_from_registry, &dialog));
    refresh_windows_column();
    update_toggle_labels();
    dialog.adjustSize();
    dialog.exec();
}

}  // namespace wq::player

#endif
