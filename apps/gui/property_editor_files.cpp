#include "property_editor.h"

#include "blocks.h"
#include "field_edit.h"
#include "gui_text.h"
#include "inspector.h"
#include "media_actions.h"
#include "page_stack.h"
#include "qt_text.h"
#include "session.h"
#include "structure_actions.h"
#include "style.h"

#include "core/bank_view.h"
#include "core/media.h"
#include "core/node_text.h"
#include "icons/icons.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <QDir>
#include <QLabel>
#include <QPushButton>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <map>
#include <utility>

namespace wq::gui {
namespace {

QString display_file_path(const std::filesystem::path& file, const std::filesystem::path& project_folder) {
    const QString full = QDir::cleanPath(QDir::fromNativeSeparators(qs(file)));
    if (project_folder.empty()) {
        return full;
    }
    QString base = QDir::cleanPath(QDir::fromNativeSeparators(qs(project_folder)));
    if (!base.endsWith(QLatin1Char('/'))) {
        base += QLatin1Char('/');
    }
#ifdef Q_OS_WIN
    constexpr auto cs = Qt::CaseInsensitive;
#else
    constexpr auto cs = Qt::CaseSensitive;
#endif
    if (full.startsWith(base, cs) && full.size() > base.size()) {
        return full.mid(base.size());
    }
    return full;
}

void add_file_path_row(Inspector& page, const std::filesystem::path& file,
                       const std::filesystem::path& project_folder) {
    auto* row = page.add_row(tx(Text::CommonFile), display_file_path(file, project_folder));
    row->setToolTip(QDir::toNativeSeparators(qs(file)));
}

}  // namespace

// A .wem shown in a bank is replaced in the language of that bank, else in
// the voice language; the header names it.
void PropertyEditor::show_media(const Target& target) {
    const auto id = target.media;
    const auto& workspace = session_.workspace();
    const auto owners = workspace.media_owners(id);
    const auto scope = media_actions::shown_in(session_, target.bank);
    const auto copy = workspace.preferred_copy(id);
    const std::uint32_t lang_id =
        target.bank ? workspace.bank_language(*target.bank) : (copy ? workspace.copy_language(*copy) : 0u);
    const std::string lang = lang_id == 0 ? std::string("SFX") : workspace.voice_language_name(lang_id);
    const QString source = media_source_path(workspace.names(), id, lang);
    set_header(icons::get(QStringLiteral("wem")), media_title(workspace.names(), id, lang),
               (owners.empty()
                    ? tx(Text::PropsSound)
                    : QStringLiteral("%1 %2").arg(object_kind_text(*owners.front()), object_title(*owners.front()))) +
                   media_actions::language_note(session_, id, scope));

    const auto copies = workspace.locate_media(id);
    const auto change = std::ranges::find_if(workspace.changes(), [id](const wq::Change& item) {
        return item.kind == wq::ChangeKind::Media && item.location.id == id;
    });
    const bool changed = change != workspace.changes().end();

    if (!copies.empty()) {
        auto* replace = add_button(QStringLiteral("replace"), tx(Text::PropsReplace));
        replace->setDefault(true);
        connect(replace, &QPushButton::clicked, this,
                [this, id, scope] { media_actions::replace(this, session_, id, scope); });
        connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtract)), &QPushButton::clicked, this,
                [this, id] { media_actions::extract(this, session_, id); });
    }
    if (changed) {
        connect(add_button(QStringLiteral("undo"), tx(Text::CommonRestoreOriginal)), &QPushButton::clicked, this,
                [this, id] { media_actions::revert(session_, id); });
    }

    auto* page = add_general_page();
    if (!source.isEmpty()) {
        page->add_row(tx(Text::PropsSourceFile), source);
    }
    if (copy) {
        try {
            const auto bytes = changed ? change->replacement.get() : workspace.media_bytes(*copy);
            page->add_section(changed ? tx(Text::CommonReplacement) : tx(Text::CommonFile));
            if (changed) {
                page->add_row(tx(Text::CommonFile), qs(change->source.filename()));
            }
            page->add_wem_rows(bytes, !changed && copy->prefetch);
            if (changed) {
                page->add_section(tx(Text::CommonOriginal));
                page->add_wem_rows(change->original, change->location.prefetch);
            }
        } catch (const std::exception& e) {
            page->add_text(qs(e.what()), QStringLiteral("warning"));
        }
    }
    page->add_section(tx(Text::PropsLocation));
    if (copies.empty()) {
        page->add_text(tx(Text::PropsNotFoundInTheOpenFiles), QStringLiteral("warning"));
    }
    for (const auto& location : copies) {
        page->add_row(qs(workspace.location_name(location)),
                      location.prefetch ? tx(Text::PropsStartOnly).arg(qs(wq::size_text(location.size)))
                                        : qs(wq::size_text(location.size)));
    }
    if (!owners.empty()) {
        page->add_section(tx(Text::PropsPlayedBy));
        for (const auto* owner : owners) {
            page->add_row(qs(owner->root().filename()), playable_link(*owner));
        }
    }
    page->add_hint(tx(Text::PropsToReplaceItJustDropA));
    pages_->add(tx(Text::CommonUsedIn), [this, owners] { return used_in_page(owners); });
}

void PropertyEditor::show_media_list(const Target& target) {
    const auto& workspace = session_.workspace();
    std::vector<std::int64_t> ids;
    std::uint64_t size = 0;
    if (target.kind == Target::Kind::BankMedia) {
        const auto index = workspace.bank_index(*target.bank);
        for (const auto& location : workspace.file_media({wq::FileKind::Bank, index.value_or(0)})) {
            ids.push_back(location.id);
            size += location.size;
        }
        set_header(icons::get(QStringLiteral("wem")), tx(Text::CommonMediaWem), qs(target.bank->filename()));
    } else if (target.kind == Target::Kind::BankStreamed) {
        // The size of the copies that are open, the first of each .wem.
        for (const auto id : wq::streamed_media(*target.bank)) {
            ids.push_back(id);
            if (const auto copy = workspace.preferred_copy(id); copy && !copy->prefetch) {
                size += copy->size;
            }
        }
        set_header(icons::get(QStringLiteral("package")), tx(Text::CommonStreamedWem), qs(target.bank->filename()));
    } else {
        for (const auto& file : workspace.media_files()) {
            ids.push_back(file.id);
            size += file.size;
        }
        set_header(icons::get(QStringLiteral("wem")), tx(Text::CommonLooseWem), tx(Text::PropsFilesNextToTheBanks));
    }
    const QString name = title_->text();
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtractAll)), &QPushButton::clicked, this,
            [this, ids, name] { media_actions::extract_all(this, session_, ids, name); });
    auto* page = add_general_page();
    page->add_section(tx(Text::CommonWemColumn));
    page->add_row(tx(Text::PropsFiles), QString::number(ids.size()));
    page->add_row(tx(Text::CommonSize), qs(wq::size_text(size)));
    if (const auto replaced = std::ranges::count_if(ids, [&](std::int64_t id) { return workspace.media_changed(id); });
        replaced > 0) {
        page->add_row(tx(Text::PropsReplaced), QString::number(replaced));
    }
}

// ---------------------------------------------------------------- files

void PropertyEditor::show_bank(const wwiser::Root& bank) {
    const auto& workspace = session_.workspace();
    const auto index = workspace.bank_index(bank).value_or(0);
    const auto& file = workspace.banks()[index];
    set_header(bank_icon(), qs(bank.filename()),
               tx(Text::PropsBankVersion).arg(bank.version()) + language_suffix(bank));

    const std::vector<const wwiser::Root*> banks{&bank};
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtractTheBanksSounds)), &QPushButton::clicked, this,
            [this, banks] { media_actions::extract_banks(this, session_, banks); });
    connect(add_button(QStringLiteral("dump"), tx(Text::PropsXMLDump)), &QPushButton::clicked, this,
            [this, banks] { media_actions::dump_xml(this, session_, banks); });

    auto* page = add_general_page();
    page->add_section(tx(Text::CommonBank));
    const auto home = workspace.home_package(index);
    if (home) {
        page->add_row(tx(Text::PropsPackage), package_link(*home));
    } else {
        add_file_path_row(*page, file.input.file, session_.project_folder());
    }
    page->add_row(tx(Text::PropsVersion), QString::number(bank.version()));
    page->add_row(tx(Text::CommonID), id_text(bank.id().value_or(0)), true);
    // Only when there are any, as a warning.
    for (const auto& [text, count] :
         {std::pair{Text::PropsParseErrors, bank.error_count()}, std::pair{Text::PropsNotParsed, bank.skip_count()}}) {
        if (count > 0) {
            page->add_row(tx(text), QString::number(count))->setObjectName(QStringLiteral("warning"));
        }
    }
    if (workspace.file_changed({wq::FileKind::Bank, index})) {
        page->add_text(tx(Text::PropsThereAreUnsavedChanges), QStringLiteral("warning"));
    }
    if (home) {
        page->add_hint(tx(Text::PropsBankOnlyInPackage));
    } else if (const auto packages = workspace.bank_packages(index); !packages.empty()) {
        page->add_section(tx(Text::PropsCopyInAPackage));
        for (const auto package : packages) {
            page->add_row(tx(Text::PropsPackage), package_link(package.index));
        }
        page->add_hint(tx(Text::PropsTheGameMayLoadTheBank));
    }

    std::map<Category, std::size_t> counts;
    for (const auto* object : wwiser::hirc_items(bank)) {
        ++counts[object_category(*object)];
    }
    page->add_section(tx(Text::PropsContents));
    for (const auto category :
         {Category::Events, Category::Actions, Category::Sounds, Category::Music, Category::Buses, Category::Other}) {
        if (counts[category] > 0) {
            page->add_row(category_title(category), QString::number(counts[category]));
        }
    }
    page->add_row(tx(Text::CommonMediaWem), QString::number(workspace.file_media({wq::FileKind::Bank, index}).size()));
    add_fields_page(bank);
}

void PropertyEditor::show_category(const Target& target) {
    const auto& hierarchy = session_.workspace().hierarchy();
    std::size_t total = 0;
    for (const auto* object : wwiser::hirc_items(*target.bank)) {
        total += object_category(*object) == target.category ? 1 : 0;
    }
    set_header(category_icon(target.category), category_title(target.category),
               qs(target.bank->filename()) + language_suffix(*target.bank));
    auto* page = add_general_page();
    page->add_section(tx(Text::PropsCategory));
    page->add_row(tx(Text::PropsObjects), QString::number(total));
    page->add_row(tx(Text::PropsTopLevel),
                  QString::number(top_objects(hierarchy, *target.bank, target.category).size()));
    page->add_hint(tx(Text::PropsObjectsInContents));
}

void PropertyEditor::show_package(std::size_t package) {
    const auto& workspace = session_.workspace();
    const auto& file = workspace.packages()[package];
    const auto& pck = *file.package;
    set_header(package_icon(), qs(file.input.file.filename()), tx(Text::PropsPackageVersion).arg(pck.version()));
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtractAllPackage)), &QPushButton::clicked, this,
            [this, package] { media_actions::extract_package(this, session_, package); });

    auto* page = add_general_page();
    page->add_section(tx(Text::PropsPackage));
    add_file_path_row(*page, file.input.file, session_.project_folder());
    page->add_row(tx(Text::PropsVersion), QString::number(pck.version()));
    page->add_row(tx(Text::PropsSoundCount), QString::number(pck.entries(wwiser::PackageTable::Sounds).size()));
    page->add_row(tx(Text::PropsBanks), QString::number(pck.entries(wwiser::PackageTable::Banks).size()));
    page->add_row(tx(Text::PropsExternal), QString::number(pck.entries(wwiser::PackageTable::Externals).size()));
    QStringList languages;
    for (const auto& [id, name] : pck.languages()) {
        languages << qs(name);
    }
    page->add_section(tx(Text::PropsLanguages));
    page->add_text(languages.isEmpty() ? QStringLiteral("—") : languages.join(QStringLiteral(", ")),
                   QStringLiteral(""));
}

void PropertyEditor::show_entry(const Target& target) {
    const auto& workspace = session_.workspace();
    const auto& pck = *workspace.packages()[target.package].package;
    const auto& entry = *target.entry;
    const bool sound = target.table == wwiser::PackageTable::Sounds;
    const QString language = qs(workspace.language_name({wq::FileKind::Package, target.package}, entry.language_id));
    set_header(sound ? icons::get(QStringLiteral("wem")) : bank_icon(),
               sound ? QStringLiteral("%1.wem").arg(entry.id) : id_text(static_cast<std::int64_t>(entry.id)),
               QStringLiteral("%1 · %2").arg(qs(workspace.packages()[target.package].input.file.filename()), language));

    if (sound) {
        const auto id = static_cast<std::int64_t>(entry.id);
        const auto language_id = entry.language_id;
        auto* replace = add_button(QStringLiteral("replace"), tx(Text::PropsReplace));
        replace->setDefault(true);
        connect(replace, &QPushButton::clicked, this,
                [this, id, language_id] { media_actions::replace(this, session_, id, {language_id, std::nullopt}); });
    }
    const auto package = target.package;
    const std::vector<wwiser::PackageEntry> entries{entry};
    if (!sound && !workspace.packed_bank(package, entry)) {
        auto* open = add_button(QStringLiteral("open"), tx(Text::PackageOpenBank));
        open->setDefault(true);
        connect(open, &QPushButton::clicked, this,
                [this, package, entries] { session_.open_packed_banks(package, entries); });
    }
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtract)), &QPushButton::clicked, this,
            [this, package, entries] { media_actions::extract_entries(this, session_, package, entries); });

    auto* page = add_general_page();
    page->add_section(tx(Text::PropsEntry));
    page->add_row(tx(Text::CommonID), id_text(static_cast<std::int64_t>(entry.id)), true);
    page->add_row(tx(Text::CommonLanguage), language);
    page->add_row(tx(Text::PropsBlock), QString::number(entry.block_size));
    page->add_row(tx(Text::CommonSize), qs(wq::size_text(entry.size)));
    if (!sound) {
        if (const auto bank = workspace.packed_bank(target.package, entry)) {
            const auto& file = workspace.banks()[*bank];
            page->add_section(file.in_package ? tx(Text::PropsBankInPackage) : tx(Text::PropsBankCopy));
            page->add_row(tx(Text::CommonBank), bank_link(*file.root));
            if (file.in_package) {
                page->add_hint(tx(Text::PropsBankOnlyInPackage));
            } else {
                page->add_text(workspace.packed_copy_changed(target.package, entry)
                                   ? tx(Text::PropsTheBankIsChangedTheCopy)
                                   : tx(Text::PropsSameAsTheOpenBankThe),
                               QStringLiteral("hint"));
            }
        } else {
            page->add_section(tx(Text::PropsBankInPackage));
            page->add_hint(tx(Text::PropsBankNotOpen));
        }
    }
    if (sound) {
        try {
            page->add_section(tx(Text::CommonFile));
            page->add_wem_rows(pck.bytes(entry));
        } catch (const std::exception& e) {
            page->add_text(qs(e.what()), QStringLiteral("warning"));
        }
        const auto owners = workspace.media_owners(static_cast<std::int64_t>(entry.id));
        if (!owners.empty()) {
            page->add_section(tx(Text::PropsPlayedBy));
            for (const auto* owner : owners) {
                page->add_row(qs(owner->root().filename()), playable_link(*owner));
            }
        }
        pages_->add(tx(Text::CommonUsedIn), [this, owners] { return used_in_page(owners); });
    }
}

}  // namespace wq::gui
