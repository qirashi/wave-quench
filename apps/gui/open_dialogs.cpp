#include "open_dialogs.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QWidget>

#ifdef _WIN32
#include <shobjidl.h>
#include <windows.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <memory>
#include <string>
#include <vector>
#endif

namespace wwgui {
namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("OpenDialogs", text);
}

QString file_filter() {
    return tr("Файлы Wwise (*.bnk *.pck *.wem);;Банки (*.bnk);;Пакеты (*.pck);;Все файлы (*)");
}

}  // namespace

#ifdef _WIN32
namespace {

using Microsoft::WRL::ComPtr;

constexpr DWORD kFolderButton = 1;

// COM for the calling thread while the window is open; Qt's thread usually
// has it already, then this one only counts.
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

// The file system path of a shell item; empty for virtual places ("This PC").
QString item_path(IShellItem* item) {
    wchar_t* raw = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw))) {
        return {};
    }
    const std::unique_ptr<wchar_t, CoTaskFree> text(raw);
    return QDir::fromNativeSeparators(QString::fromWCharArray(text.get()));
}

QStringList result_paths(IFileOpenDialog& dialog) {
    ComPtr<IShellItemArray> items;
    DWORD count = 0;
    if (FAILED(dialog.GetResults(&items)) || FAILED(items->GetCount(&count))) {
        return {};
    }
    QStringList paths;
    for (DWORD i = 0; i < count; ++i) {
        ComPtr<IShellItem> item;
        if (SUCCEEDED(items->GetItemAt(i, &item))) {
            if (const QString path = item_path(item.Get()); !path.isEmpty()) {
                paths << path;
            }
        }
    }
    return paths;
}

// "Выбрать эту папку": remembers the folder the window shows and closes it.
class FolderButtonEvents
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          IFileDialogEvents, IFileDialogControlEvents> {
public:
    const QString& chosen() const noexcept { return chosen_; }

    IFACEMETHODIMP OnButtonClicked(IFileDialogCustomize* customize, DWORD id) override {
        ComPtr<IFileDialog> dialog;
        ComPtr<IShellItem> folder;
        if (id != kFolderButton || FAILED(customize->QueryInterface(IID_PPV_ARGS(&dialog))) ||
            FAILED(dialog->GetFolder(&folder))) {
            return S_OK;
        }
        chosen_ = item_path(folder.Get());
        if (!chosen_.isEmpty()) {
            dialog->Close(S_FALSE);
        }
        return S_OK;
    }

    // The rest of both interfaces: nothing to do.
    IFACEMETHODIMP OnFileOk(IFileDialog*) override { return S_OK; }
    IFACEMETHODIMP OnFolderChanging(IFileDialog*, IShellItem*) override { return S_OK; }
    IFACEMETHODIMP OnFolderChange(IFileDialog*) override { return S_OK; }
    IFACEMETHODIMP OnSelectionChange(IFileDialog*) override { return S_OK; }
    IFACEMETHODIMP OnShareViolation(IFileDialog*, IShellItem*, FDE_SHAREVIOLATION_RESPONSE*) override {
        return E_NOTIMPL;
    }
    IFACEMETHODIMP OnTypeChange(IFileDialog*) override { return S_OK; }
    IFACEMETHODIMP OnOverwrite(IFileDialog*, IShellItem*, FDE_OVERWRITE_RESPONSE*) override { return E_NOTIMPL; }
    IFACEMETHODIMP OnItemSelected(IFileDialogCustomize*, DWORD, DWORD) override { return S_OK; }
    IFACEMETHODIMP OnCheckButtonToggled(IFileDialogCustomize*, DWORD, BOOL) override { return S_OK; }
    IFACEMETHODIMP OnControlActivating(IFileDialogCustomize*, DWORD) override { return S_OK; }

private:
    QString chosen_;
};

HWND owner_window(QWidget* parent) {
    return parent ? reinterpret_cast<HWND>(parent->window()->winId()) : nullptr;
}

// The open window with the title, the start folder and the options; null if
// the system has none.
ComPtr<IFileOpenDialog> make_dialog(const QString& title, const QString& start, FILEOPENDIALOGOPTIONS extra) {
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        return nullptr;
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | extra | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title.toStdWString().c_str());
    ComPtr<IShellItem> folder;
    const std::wstring start_path = QDir::toNativeSeparators(start).toStdWString();
    if (!start.isEmpty() && SUCCEEDED(SHCreateItemFromParsingName(start_path.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dialog->SetFolder(folder.Get());
    }
    return dialog;
}

// The filter of file_filter() in the window's own form: names and patterns.
struct FileTypes {
    std::vector<std::wstring> texts;
    std::vector<COMDLG_FILTERSPEC> specs;
};

FileTypes file_types() {
    FileTypes types;
    const QStringList entries = file_filter().split(QStringLiteral(";;"));
    for (const QString& entry : entries) {
        const auto open = entry.lastIndexOf(QLatin1Char('('));
        types.texts.push_back(entry.left(open).trimmed().toStdWString());
        types.texts.push_back(entry.mid(open + 1).chopped(1).replace(QLatin1Char(' '), QLatin1Char(';')).toStdWString());
    }
    for (std::size_t i = 0; i + 1 < types.texts.size(); i += 2) {
        types.specs.push_back({types.texts[i].c_str(), types.texts[i + 1].c_str()});
    }
    return types;
}

QStringList native_files_or_folder(QWidget* parent, const QString& title, const QString& start, bool& available) {
    const ComScope com;
    const auto dialog = make_dialog(title, start, FOS_FILEMUSTEXIST);
    ComPtr<IFileDialogCustomize> customize;
    if (!dialog || FAILED(dialog.As(&customize))) {
        available = false;
        return {};
    }
    const FileTypes types = file_types();
    dialog->SetFileTypes(static_cast<UINT>(types.specs.size()), types.specs.data());
    customize->AddPushButton(kFolderButton, tr("Выбрать эту папку").toStdWString().c_str());

    auto events = Microsoft::WRL::Make<FolderButtonEvents>();
    DWORD cookie = 0;
    const bool advised = events && SUCCEEDED(dialog->Advise(events.Get(), &cookie));
    const HRESULT shown = dialog->Show(owner_window(parent));
    if (advised) {
        dialog->Unadvise(cookie);
    }
    if (events && !events->chosen().isEmpty()) {
        return {events->chosen()};
    }
    return shown == S_OK ? result_paths(*dialog.Get()) : QStringList{};
}

QStringList native_folders(QWidget* parent, const QString& title, const QString& start, bool& available) {
    const ComScope com;
    const auto dialog = make_dialog(title, start, FOS_PICKFOLDERS);
    if (!dialog) {
        available = false;
        return {};
    }
    return dialog->Show(owner_window(parent)) == S_OK ? result_paths(*dialog.Get()) : QStringList{};
}

}  // namespace
#endif

QStringList choose_files_or_folder(QWidget* parent, const QString& title, const QString& start) {
#ifdef _WIN32
    bool available = true;
    QStringList paths = native_files_or_folder(parent, title, start, available);
    if (available) {
        return paths;
    }
#endif
    return QFileDialog::getOpenFileNames(parent, title, start, file_filter());
}

QStringList choose_folders(QWidget* parent, const QString& title, const QString& start) {
#ifdef _WIN32
    bool available = true;
    QStringList paths = native_folders(parent, title, start, available);
    if (available) {
        return paths;
    }
#endif
    const QString folder = QFileDialog::getExistingDirectory(parent, title, start);
    return folder.isEmpty() ? QStringList{} : QStringList{folder};
}

}  // namespace wwgui
