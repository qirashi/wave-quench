#include "package_view.hpp"

#include "blocks.hpp"
#include "icons.hpp"
#include "inspector.hpp"
#include "package_model.hpp"
#include "player_bar.hpp"
#include "qt_text.hpp"
#include "session.hpp"

#include "core/node_text.hpp"
#include "core/wem_info.hpp"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QTabBar>
#include <QTableView>
#include <QVBoxLayout>

#include <array>
#include <exception>

namespace wwgui {
namespace {

const QString kPackageFolder = QStringLiteral("package");
constexpr std::array kTables{wwiser::PackageTable::Banks, wwiser::PackageTable::Sounds,
                             wwiser::PackageTable::Externals};

}  // namespace

PackageView::PackageView(Session& session, Playback& playback, QWidget* parent)
    : QWidget(parent), session_(session), playback_(playback) {
    model_ = new PackageModel(session_, this);
    filter_ = new QSortFilterProxyModel(this);
    filter_->setSourceModel(model_);
    filter_->setFilterKeyColumn(-1);
    filter_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    filter_->setSortRole(Qt::UserRole);

    table_ = new QTableView(this);
    table_->setModel(filter_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setSortingEnabled(true);
    table_->sortByColumn(-1, Qt::AscendingOrder);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 10);
    table_->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    table_->setShowGrid(false);
    table_->horizontalHeader()->setSectionResizeMode(PackageModel::UsedBy, QHeaderView::Stretch);
    table_->setColumnWidth(PackageModel::Id, 120);
    table_->setColumnWidth(PackageModel::Language, 80);
    table_->setColumnWidth(PackageModel::Size, 100);
    table_->setColumnWidth(PackageModel::Offset, 110);
    table_->setColumnWidth(PackageModel::Status, 90);

    inspector_ = new Inspector(this);

    auto* center = new QWidget(this);
    auto* center_layout = new QVBoxLayout(center);
    center_layout->setContentsMargins(0, 0, 0, 0);
    center_layout->setSpacing(6);
    center_layout->addWidget(make_header());
    center_layout->addWidget(list_block(table_, center));
    center_layout->addWidget(make_actions());

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(with_inspector(center, inspector_, this));

    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, &PackageView::show_details);
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this, &PackageView::show_details);
    connect(table_, &QTableView::doubleClicked, this, [this](const QModelIndex& index) {
        const auto* entry = model_->entry(filter_->mapToSource(index));
        if (entry && model_->table() == wwiser::PackageTable::Sounds) {
            emit open_events(QString::number(entry->id));
        }
    });
    auto* play = new QShortcut(QKeySequence(Qt::Key_Space), table_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(play, &QShortcut::activated, this, [this] {
        const auto package = current_package();
        const auto* entry = model_->entry(filter_->mapToSource(table_->currentIndex()));
        if (package && entry && model_->table() == wwiser::PackageTable::Sounds) {
            playback_.toggle(entry_sound(*package, *entry));
        }
    });
    show_details();
}

// The copy of one language, as the package keeps it.
Playback::Sound PackageView::entry_sound(std::size_t package, const wwiser::PackageEntry& entry) const {
    const auto& workspace = session_.workspace();
    return {QStringLiteral("pck:%1:%2:%3").arg(package).arg(entry.language_id).arg(entry.id),
            QStringLiteral("%1.wem").arg(entry.id), [&workspace, package, entry] {
                const auto bytes = workspace.packages().at(package).package->bytes(entry);
                return std::vector<std::uint8_t>(bytes.begin(), bytes.end());
            }};
}

QWidget* PackageView::make_header() {
    auto* bar = new QWidget(this);
    package_ = new QComboBox(bar);
    package_->setMinimumWidth(240);
    tabs_ = new QTabBar(bar);
    tabs_->setDrawBase(false);
    tabs_->addTab(tr("Банки"));
    tabs_->addTab(tr("Звуки"));
    tabs_->addTab(tr("Внешние"));
    tabs_->setCurrentIndex(1);
    search_ = new QLineEdit(bar);
    search_->setPlaceholderText(tr("Фильтр по ID или имени"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(package_);
    layout->addWidget(tabs_);
    layout->addWidget(search_, 1);

    connect(package_, &QComboBox::currentIndexChanged, this, &PackageView::show_table);
    connect(tabs_, &QTabBar::currentChanged, this, &PackageView::show_table);
    connect(search_, &QLineEdit::textChanged, filter_, &QSortFilterProxyModel::setFilterFixedString);
    return bar;
}

QWidget* PackageView::make_actions() {
    auto* bar = new QWidget(this);
    selection_ = new QLabel(bar);
    selection_->setObjectName(QStringLiteral("muted"));
    extract_ = new QPushButton(icons::get(QStringLiteral("extract")), tr("Извлечь выбранные…"), bar);
    replace_ = new QPushButton(icons::get(QStringLiteral("replace")), tr("Заменить…"), bar);
    replace_->setDefault(true);

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(selection_);
    layout->addStretch();
    layout->addWidget(extract_);
    layout->addWidget(replace_);

    connect(extract_, &QPushButton::clicked, this, &PackageView::extract_selected);
    connect(replace_, &QPushButton::clicked, this, &PackageView::replace_current);
    return bar;
}

std::optional<std::size_t> PackageView::current_package() const {
    const QVariant value = package_->currentData();
    if (!value.isValid()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(value.toULongLong());
}

void PackageView::fill_packages() {
    const auto current = current_package();
    QSignalBlocker block(package_);
    package_->clear();
    const auto& packages = session_.workspace().packages();
    for (std::size_t i = 0; i < packages.size(); ++i) {
        package_->addItem(qs(packages[i].input.file.filename()), QVariant::fromValue(static_cast<qulonglong>(i)));
    }
    if (current && *current < packages.size()) {
        package_->setCurrentIndex(static_cast<int>(*current));
    }
}

void PackageView::rebuild() {
    fill_packages();
    show_table();
}

void PackageView::refresh() {
    model_->refresh();
    show_details();
}

void PackageView::show_package(std::size_t index) {
    if (static_cast<int>(index) < package_->count()) {
        package_->setCurrentIndex(static_cast<int>(index));
    }
}

void PackageView::update_tabs() {
    const auto package = current_package();
    const auto& packages = session_.workspace().packages();
    const QStringList titles{tr("Банки"), tr("Звуки"), tr("Внешние")};
    for (int i = 0; i < tabs_->count(); ++i) {
        const auto count = package ? packages[*package].package->entries(kTables[static_cast<std::size_t>(i)]).size()
                                   : std::size_t{0};
        tabs_->setTabText(i, QStringLiteral("%1  %2").arg(titles[i]).arg(count));
    }
}

void PackageView::show_table() {
    update_tabs();
    model_->show(current_package(), kTables[static_cast<std::size_t>(std::max(0, tabs_->currentIndex()))]);
    show_details();
}

void PackageView::show_details() {
    const auto rows = table_->selectionModel()->selectedRows();
    selection_->setText(rows.isEmpty() ? QString() : tr("Выбрано: %1").arg(rows.size()));
    const auto* current = model_->entry(filter_->mapToSource(table_->currentIndex()));
    extract_->setEnabled(!rows.isEmpty());
    replace_->setEnabled(current && model_->table() == wwiser::PackageTable::Sounds);

    inspector_->clear();
    const auto package = current_package();
    if (!package) {
        inspector_->set_title(tr("Нет пакетов"));
        inspector_->add_text(tr("Откройте .pck: в нём лежат потоковые .wem и банки, которые игра читает из пакета."));
        inspector_->finish();
        return;
    }
    const auto& file = session_.workspace().packages()[*package];
    const auto& pck = *file.package;
    inspector_->set_title(qs(file.input.file.filename()), qs(file.input.file.parent_path()));
    inspector_->add_section(tr("Пакет"));
    inspector_->add_row(tr("Версия"), QString::number(pck.version()));
    inspector_->add_row(tr("Банков"), QString::number(pck.entries(wwiser::PackageTable::Banks).size()));
    inspector_->add_row(tr("Звуков"), QString::number(pck.entries(wwiser::PackageTable::Sounds).size()));
    inspector_->add_row(tr("Внешних"), QString::number(pck.entries(wwiser::PackageTable::Externals).size()));
    QStringList languages;
    for (const auto& [id, name] : pck.languages()) {
        languages << qs(name);
    }
    inspector_->add_row(tr("Языки"), languages.join(QStringLiteral(", ")));
    auto* everything = new QPushButton(icons::get(QStringLiteral("extract")), tr("Извлечь всё в папку…"));
    connect(everything, &QPushButton::clicked, this, &PackageView::extract_everything);
    inspector_->add_widget(everything);

    if (current) {
        inspector_->add_section(tr("Запись %1").arg(current->id));
        inspector_->add_row(tr("Язык"), qs(session_.workspace().language_name({wwtools::FileKind::Package, *package},
                                                                              current->language_id)));
        inspector_->add_row(tr("Блок"), QString::number(current->block_size));
        if (model_->table() == wwiser::PackageTable::Sounds) {
            try {
                const auto bytes = pck.bytes(*current);
                const auto info = wwtools::read_wem_info(bytes);
                inspector_->add_widget(new PlayerBar(playback_, entry_sound(*package, *current), std::nullopt,
                                                     info ? info->seconds() : std::nullopt),
                                       true);
                inspector_->add_wem_rows(bytes);
            } catch (const std::exception& e) {
                inspector_->add_text(qs(e.what()), QStringLiteral("warning"));
            }
            const auto owners = session_.workspace().media_owners(static_cast<std::int64_t>(current->id));
            if (!owners.empty()) {
                inspector_->add_section(tr("Используется в"));
                for (const auto* owner : owners) {
                    const auto name = wwtools::object_name(*owner);
                    inspector_->add_row(qs(owner->root().filename()),
                                        name.empty() ? qs(wwtools::object_kind(*owner)) : qs(name));
                }
            }
            auto* events = new QPushButton(icons::get(QStringLiteral("events")), tr("Найти в событиях"));
            const QString search = QString::number(current->id);
            connect(events, &QPushButton::clicked, this, [this, search] { emit open_events(search); });
            inspector_->add_widget(events);
        } else {
            inspector_->add_row(tr("Размер"), qs(wwtools::size_text(current->size)));
        }
    }
    inspector_->finish();
}

void PackageView::extract_selected() {
    const auto package = current_package();
    const auto rows = table_->selectionModel()->selectedRows();
    if (!package || rows.isEmpty()) {
        return;
    }
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Извлечь записи"), last_folder(kPackageFolder));
    if (folder.isEmpty()) {
        return;
    }
    remember_folder(kPackageFolder, folder);
    const auto& pck = *session_.workspace().packages()[*package].package;
    int written = 0;
    for (const QModelIndex& row : rows) {
        const auto* entry = model_->entry(filter_->mapToSource(row));
        if (!entry) {
            continue;
        }
        const QString path = QDir(folder).filePath(qs(pck.entry_path(*entry)));
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (write_file(path, pck.bytes(*entry))) {
            ++written;
        } else {
            session_.log(wwiser::LogLevel::Error, tr("Не удалось записать %1").arg(path));
        }
    }
    session_.log(wwiser::LogLevel::Info, tr("Извлечено %1 файл(ов) в %2").arg(written).arg(folder));
}

void PackageView::extract_everything() {
    const auto package = current_package();
    if (!package) {
        return;
    }
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Извлечь всё"), last_folder(kPackageFolder));
    if (folder.isEmpty()) {
        return;
    }
    remember_folder(kPackageFolder, folder);
    try {
        const auto count = session_.workspace().packages()[*package].package->extract(to_path(folder));
        session_.log(wwiser::LogLevel::Info, tr("Извлечено %1 файл(ов) в %2").arg(count).arg(folder));
    } catch (const std::exception& e) {
        QMessageBox::warning(this, tr("Извлечь всё"), qs(e.what()));
    }
}

void PackageView::replace_current() {
    const auto* entry = model_->entry(filter_->mapToSource(table_->currentIndex()));
    if (!entry || model_->table() != wwiser::PackageTable::Sounds) {
        return;
    }
    const auto id = static_cast<std::int64_t>(entry->id);
    const auto language = entry->language_id;
    const QString file = QFileDialog::getOpenFileName(this, tr("Заменить %1.wem").arg(id),
                                                      last_folder(QStringLiteral("wem")),
                                                      tr("Звук Wwise (*.wem);;Все файлы (*)"));
    if (file.isEmpty()) {
        return;
    }
    remember_folder(QStringLiteral("wem"), file);
    if (const auto error = session_.replace_media(id, file, language)) {
        QMessageBox::warning(this, tr("Замена .wem"), *error);
    }
}

}  // namespace wwgui
