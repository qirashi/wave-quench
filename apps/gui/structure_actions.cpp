#include "structure_actions.h"

#include "add_sounds_dialog.h"
#include "icons.h"
#include "media_actions.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"

#include "core/media.h"
#include "core/node_text.h"
#include "core/variants.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMenu>
#include <QMessageBox>

#include <algorithm>
#include <cstdint>
#include <optional>

namespace wwgui::structure_actions {
namespace {

constexpr int kListedReferences = 8;

QString tr(const char* text) {
    return QCoreApplication::translate("StructureActions", text);
}

// The object of that id in that bank: the hierarchy keeps one per id, of the
// bank loaded first.
const wwiser::Object* find_in_bank(const wwiser::Root& bank, std::int64_t id) {
    for (const auto* object : wwtools::hirc_items(bank)) {
        if (wwiser::Hierarchy::id(*object) == id) {
            return object;
        }
    }
    return nullptr;
}

const wwiser::Root* bank_at(const Session& session, std::size_t index) {
    const auto& banks = session.workspace().banks();
    return index < banks.size() ? banks[index].root.get() : nullptr;
}

QString reference_line(const wwtools::Reference& reference) {
    return QStringLiteral("• %1 (%2, %3)")
        .arg(object_title(*reference.object), qs(reference.field->name()), qs(reference.object->root().filename()));
}

// One per line; the rest counted.
QString references_text(const std::vector<wwtools::Reference>& references) {
    QStringList lines;
    for (const auto& reference : references) {
        if (lines.size() == kListedReferences) {
            lines << tr("…и ещё %1").arg(references.size() - kListedReferences);
            break;
        }
        lines << reference_line(reference);
    }
    return lines.join(QLatin1Char('\n'));
}

// References to the child and its descendants from outside of them, but the
// container's own lists of the child.
std::vector<wwtools::Reference> outside_references(const Session& session, const wwiser::Object& container,
                                                   std::span<const std::int64_t> removed) {
    std::vector<wwtools::Reference> found;
    const auto inside = [&removed](const wwiser::Object& object) {
        return std::ranges::find(removed, wwiser::Hierarchy::id(object).value_or(0)) != removed.end();
    };
    for (const auto id : removed) {
        for (const auto& reference : session.workspace().references(id)) {
            const bool own_list = reference.object == &container && id == removed.front();
            if (!own_list && !inside(*reference.object)) {
                found.push_back(reference);
            }
        }
    }
    return found;
}

QString dropped_summary(const std::vector<wwtools::DroppedReference>& dropped) {
    const auto count = [&dropped](wwtools::ReferenceFix fix) {
        return std::ranges::count_if(dropped, [fix](const auto& reference) { return reference.fix == fix; });
    };
    const auto kept = count(wwtools::ReferenceFix::Kept);
    const auto removed = static_cast<std::ptrdiff_t>(dropped.size()) - kept;
    QString text = tr("убрано ссылок: %1 (действий: %2, записей в событиях: %3)")
                       .arg(removed)
                       .arg(count(wwtools::ReferenceFix::Action))
                       .arg(count(wwtools::ReferenceFix::EventAction));
    if (kept > 0) {
        text += tr(", осталось: %1").arg(kept);
    }
    return text;
}

}  // namespace

const wwiser::Object* sound_container(const Session& session, const wwiser::Object& child) {
    const auto* parent = session.workspace().hierarchy().parent(child);
    if (parent && &parent->root() != &child.root()) {
        parent = find_in_bank(child.root(), wwiser::Hierarchy::id(*parent).value_or(0));
    }
    return parent && wwtools::takes_sounds(*parent) ? parent : nullptr;
}

QString add_text(const wwiser::Object& container) {
    switch (wwtools::container_kind(container).value_or(wwtools::ContainerKind::Random)) {
        case wwtools::ContainerKind::Random: return tr("Добавить варианты…");
        case wwtools::ContainerKind::Switch: return tr("Добавить звуки…");
        case wwtools::ContainerKind::Blend: return tr("Добавить слои…");
    }
    return {};
}

void add_sounds(QWidget* parent, Session& session, const wwiser::Object& container, const QStringList& files) {
    const QString title = tr("Добавить звуки");
    const auto* like = wwtools::variant_template(container);
    if (!like) {
        QMessageBox::information(parent, title,
                                 tr("В контейнере и вложенных в него нет звука с .wem: новому звуку не с чего взять "
                                    "настройки."));
        return;
    }
    const auto choice = choose_new_sounds(parent, session.workspace(), container, *like, files);
    const auto bank = session.workspace().bank_index(container.root());
    if (!choice || choice->files.isEmpty() || !bank) {
        return;
    }
    const auto container_id = wwiser::Hierarchy::id(container).value_or(0);
    const auto like_id = wwiser::Hierarchy::id(*like).value_or(0);
    const auto media = wwiser::Hierarchy::sources(*like).front().source_id;
    QElapsedTimer timer;
    timer.start();
    auto encoded = media_actions::encode_like(parent, session, media, choice->files, title);
    std::size_t added = 0;
    for (auto& wem : encoded) {
        // Each edit parses the bank again: the objects are looked up anew.
        const auto* root = bank_at(session, *bank);
        const auto* target = root ? find_in_bank(*root, container_id) : nullptr;
        const auto* source = root ? find_in_bank(*root, like_id) : nullptr;
        if (!target || !source) {
            break;
        }
        if (const auto error = session.add_variant(*target, *source, std::move(wem), choice->options)) {
            QMessageBox::warning(parent, title, *error);
            break;
        }
        ++added;
    }
    if (added > 0) {
        session.log(wwiser::LogLevel::Info, tr("В контейнер %1 добавлено звуков: %2, закодированы как %3.wem (%4 с)")
                                                .arg(container_id)
                                                .arg(added)
                                                .arg(media)
                                                .arg(static_cast<double>(timer.elapsed()) / 1000.0, 0, 'f', 1));
    }
}

void remove_sound(QWidget* parent, Session& session, const wwiser::Object& child) {
    const QString title = tr("Удалить из контейнера");
    const auto* container = sound_container(session, child);
    if (!container) {
        return;
    }
    if (wwtools::bank_children(*container).size() < 2) {
        QMessageBox::information(parent, title, tr("Это единственный звук контейнера: его нельзя удалить."));
        return;
    }
    const auto id = wwiser::Hierarchy::id(child).value_or(0);
    const auto removed = wwtools::subtree(child.root(), id);
    const auto others = outside_references(session, *container, removed);
    const bool in_bank = std::ranges::any_of(
        others, [&child](const wwtools::Reference& reference) { return &reference.object->root() == &child.root(); });

    QString text = tr("Удалить %1 из %2?").arg(object_title(child), object_title(*container));
    if (removed.size() > 1) {
        text += tr("\nВместе с ним уйдут вложенные объекты: %1.").arg(removed.size() - 1);
    }
    text += tr("\nИх .wem уйдут из банка, если их больше никто не играет; в .pck они остаются.");
    if (!others.empty()) {
        text += tr("\n\nНа удаляемое ссылаются и другие объекты:\n%1").arg(references_text(others));
    }
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::Yes | QMessageBox::No, parent);
    box.button(QMessageBox::Yes)->setText(tr("Удалить"));
    box.button(QMessageBox::No)->setText(tr("Отмена"));
    box.setDefaultButton(QMessageBox::No);
    QCheckBox drop(tr("Убрать эти ссылки в %1").arg(qs(child.root().filename())));
    drop.setToolTip(tr("Действия на него удаляются вместе с записями в событиях; списки детей, плейлисты, "
                       "переключатели и слои теряют запись. Ссылки из других банков остаются."));
    drop.setChecked(true);
    if (in_bank) {
        box.setCheckBox(&drop);
    }
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    const auto container_id = wwiser::Hierarchy::id(*container).value_or(0);
    std::vector<wwtools::DroppedReference> dropped;
    if (const auto error = session.remove_variant(*container, child, in_bank && drop.isChecked(), &dropped)) {
        QMessageBox::warning(parent, title, *error);
        return;
    }
    QString report = tr("%1 удалён из контейнера %2").arg(id).arg(container_id);
    if (!dropped.empty()) {
        report += QStringLiteral(": ") + dropped_summary(dropped);
    }
    session.log(wwiser::LogLevel::Info, report);
}

std::vector<std::int64_t> container_media(const wwiser::Object& container) {
    std::vector<std::int64_t> media;
    for (const auto* child : wwtools::bank_children(container)) {
        const auto sources = wwiser::Hierarchy::sources(*child);
        if (!sources.empty()) {
            media.push_back(sources.front().source_id);
        }
    }
    return media;
}

void replace_in_order(QWidget* parent, Session& session, const wwiser::Object& container, const QStringList& files) {
    const QString title = tr("Заменить звуки по порядку");
    const auto media = container_media(container);
    if (media.empty()) {
        QMessageBox::information(parent, title, tr("У контейнера нет звуков со своим .wem."));
        return;
    }
    const QStringList chosen =
        files.isEmpty()
            ? media_actions::choose_sounds(parent, tr("Звуки для %1 (по порядку, до %2)").arg(object_title(container)).arg(media.size()))
            : files;
    std::vector<media_actions::FileForWem> replacements;
    for (std::size_t i = 0; i < media.size() && i < static_cast<std::size_t>(chosen.size()); ++i) {
        replacements.push_back({media[i], chosen[static_cast<int>(i)]});
    }
    media_actions::replace_each(parent, session, replacements, title);
}

void replace_all(QWidget* parent, Session& session, const wwiser::Object& container, const QString& file) {
    std::vector<media_actions::FileForWem> replacements;
    for (const auto id : container_media(container)) {
        replacements.push_back({id, file});
    }
    media_actions::replace_each(parent, session, replacements, tr("Заменить все звуки контейнера"));
}

void dropped(QWidget* parent, Session& session, const wwiser::Object* object, std::optional<std::int64_t> media,
             const QStringList& files, QPoint at) {
    if (files.isEmpty()) {
        return;
    }
    if (!object || !wwtools::takes_sounds(*object)) {
        if (media && files.size() == 1) {
            media_actions::replace_with(parent, session, *media, files.front());
        }
        return;
    }
    const auto ids = container_media(*object);
    QMenu menu(parent);
    QString add = add_text(*object);
    add.chop(1);  // "…": the dialog follows anyway
    const QAction* add_action =
        menu.addAction(icons::get(QStringLiteral("add")), tr("%1 (%2)…").arg(add).arg(files.size()));
    const QAction* replace_one = nullptr;
    const QAction* in_order = nullptr;
    const QAction* all = nullptr;
    if (ids.size() == 1 && files.size() == 1) {
        replace_one = menu.addAction(icons::get(QStringLiteral("replace")), tr("Заменить %1.wem").arg(ids.front()));
    } else if (!ids.empty()) {
        const auto count = std::min<std::size_t>(ids.size(), static_cast<std::size_t>(files.size()));
        in_order = menu.addAction(icons::get(QStringLiteral("replace")),
                                  tr("Заменить звуки по порядку (%1 из %2)").arg(count).arg(ids.size()));
        if (files.size() == 1) {
            all = menu.addAction(icons::get(QStringLiteral("replace")),
                                 tr("Заменить все %1 звуков этим файлом").arg(ids.size()));
        }
    }
    menu.addSeparator();
    menu.addAction(tr("Отмена"));
    // Run after the menu is closed: an edit rebuilds the views.
    const QAction* chosen = menu.exec(at);
    if (!chosen) {
        return;
    }
    if (chosen == add_action) {
        add_sounds(parent, session, *object, files);
    } else if (chosen == replace_one) {
        media_actions::replace_with(parent, session, ids.front(), files.front());
    } else if (chosen == in_order) {
        replace_in_order(parent, session, *object, files);
    } else if (chosen == all) {
        replace_all(parent, session, *object, files.front());
    }
}

}  // namespace wwgui::structure_actions
