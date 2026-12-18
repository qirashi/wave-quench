#include "open_dialogs.h"

#include "gui_text.h"

#include <QDir>
#include <QFileDialog>
#include <QWidget>

#ifdef _WIN32
#include <shobjidl.h>
#include <windows.h>
#include <wrl/client.h>

#include <memory>
#include <string>
#elif defined(__linux__)
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QLabel>
#include <QPushButton>
#include <QTreeView>
#include <QVBoxLayout>
#endif

namespace wq::gui {

#ifdef _WIN32
namespace {

using Microsoft::WRL::ComPtr;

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

HWND owner_window(QWidget* parent) {
    return parent ? reinterpret_cast<HWND>(parent->window()->winId()) : nullptr;
}

// QFileDialog picks one folder only; the system window takes several.
// `available` is false if the system has no such window.
QStringList native_folders(QWidget* parent, const QString& title, const QString& start, bool& available) {
    const ComScope com;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
        available = false;
        return {};
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(title.toStdWString().c_str());
    ComPtr<IShellItem> folder;
    const std::wstring start_path = QDir::toNativeSeparators(start).toStdWString();
    if (!start.isEmpty() &&
        SUCCEEDED(SHCreateItemFromParsingName(start_path.c_str(), nullptr, IID_PPV_ARGS(&folder)))) {
        dialog->SetFolder(folder.Get());
    }
    return dialog->Show(owner_window(parent)) == S_OK ? result_paths(*dialog.Get()) : QStringList{};
}

}  // namespace
#endif

QStringList choose_files(QWidget* parent, const QString& title, const QString& start) {
    return QFileDialog::getOpenFileNames(parent, title, start, tx(Text::OpenDialogBankFilesBnkPckWem));
}

QStringList choose_folders(QWidget* parent, const QString& title, const QString& start) {
#ifdef __linux__
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.resize(640, 480);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tx(Text::OpenDialogSelectFolders), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* tree = new QTreeView(&dialog);
    auto* folders = new QFileSystemModel(tree);
    folders->setFilter(QDir::AllDirs | QDir::NoDotAndDotDot | QDir::Hidden);
    tree->setModel(folders);
    tree->setRootIndex(folders->setRootPath(QDir::rootPath()));
    tree->setHeaderHidden(true);
    tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (int column = 1; column < folders->columnCount(); ++column) {
        tree->hideColumn(column);
    }
    const auto initial = QFileInfo(start).isDir() ? start : QDir::homePath();
    const auto start_index = folders->index(initial);
    for (auto index = start_index.parent(); index.isValid(); index = index.parent()) {
        tree->expand(index);
    }
    tree->selectionModel()->setCurrentIndex(start_index, QItemSelectionModel::NoUpdate);
    layout->addWidget(tree);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, &dialog);
    auto* open = buttons->button(QDialogButtonBox::Open);
    const auto update_open = [tree, open] { open->setEnabled(tree->selectionModel()->hasSelection()); };
    QObject::connect(tree->selectionModel(), &QItemSelectionModel::selectionChanged, &dialog, update_open);
    update_open();
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    QStringList paths;
    if (dialog.exec() == QDialog::Accepted) {
        for (const auto& index : tree->selectionModel()->selectedRows()) {
            paths << folders->filePath(index);
        }
    }
    return paths;
#else
#ifdef _WIN32
    bool available = true;
    QStringList paths = native_folders(parent, title, start, available);
    if (available) {
        return paths;
    }
#endif
    const QString folder = choose_folder(parent, title, start);
    return folder.isEmpty() ? QStringList{} : QStringList{folder};
#endif
}

QString choose_folder(QWidget* parent, const QString& title, const QString& start) {
    return QFileDialog::getExistingDirectory(parent, title, start);
}

}  // namespace wq::gui
