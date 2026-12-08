#include "structure_actions.h"

#include "add_sounds_dialog.h"
#include "gui_text.h"
#include "media_actions.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"

#include "core/variants.h"
#include "icons/icons.h"

#include <wwiser/hierarchy.h>
#include <wwiser/references.h>

#include <QAbstractButton>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QMenu>
#include <QMessageBox>

#include <algorithm>
#include <cstdint>
#include <optional>

namespace wq::gui::structure_actions {
namespace {

constexpr int kListedReferences = 8;

// The object of that id in that bank: the hierarchy keeps one per id, of the
// bank loaded first.
const wwiser::Object* find_in_bank(const wwiser::Root& bank, std::int64_t id) {
    for (const auto* object : wwiser::hirc_items(bank)) {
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

QString reference_line(const wwiser::Reference& reference) {
    return QStringLiteral("• %1 (%2, %3)")
        .arg(object_title(*reference.object), qs(reference.field->name()), qs(reference.object->root().filename()));
}

// One per line; the rest counted.
QString references_text(const std::vector<wwiser::Reference>& references) {
    QStringList lines;
    for (const auto& reference : references) {
        if (lines.size() == kListedReferences) {
            lines << tx(Text::StructureAndMore).arg(references.size() - kListedReferences);
            break;
        }
        lines << reference_line(reference);
    }
    return lines.join(QLatin1Char('\n'));
}

// References to the child and its descendants from outside of them, but the
// container's own lists of the child.
std::vector<wwiser::Reference> outside_references(const Session& session, const wwiser::Object& container,
                                                  std::span<const std::int64_t> removed) {
    std::vector<wwiser::Reference> found;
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

QString dropped_summary(const std::vector<wwiser::DroppedReference>& dropped) {
    const auto count = [&dropped](wwiser::ReferenceFix fix) {
        return std::ranges::count_if(dropped, [fix](const auto& reference) { return reference.fix == fix; });
    };
    const auto kept = count(wwiser::ReferenceFix::Kept);
    const auto removed = static_cast<std::ptrdiff_t>(dropped.size()) - kept;
    QString text = tx(Text::StructureReferencesRemovedActionsEventEntries)
                       .arg(removed)
                       .arg(count(wwiser::ReferenceFix::Action))
                       .arg(count(wwiser::ReferenceFix::EventAction));
    if (kept > 0) {
        text += tx(Text::StructureReferencesLeft).arg(kept);
    }
    return text;
}

}  // namespace

const wwiser::Object* sound_container(const Session& session, const wwiser::Object& child) {
    const auto* parent = session.workspace().hierarchy().parent(child);
    if (parent && &parent->root() != &child.root()) {
        parent = find_in_bank(child.root(), wwiser::Hierarchy::id(*parent).value_or(0));
    }
    return parent && wq::takes_sounds(*parent) ? parent : nullptr;
}

QString add_text(const wwiser::Object& container) {
    switch (wq::container_kind(container).value_or(wq::ContainerKind::Random)) {
        case wq::ContainerKind::Random: return tx(Text::StructureAddVariants);
        case wq::ContainerKind::Switch: return tx(Text::StructureAddSounds);
        case wq::ContainerKind::Blend: return tx(Text::StructureAddLayers);
    }
    return {};
}

void add_sounds(QWidget* parent, Session& session, const wwiser::Object& container, const QStringList& files) {
    const QString title = tx(Text::CommonAddSounds);
    const auto* like = wq::variant_template(container);
    if (!like) {
        QMessageBox::information(parent, title, tx(Text::StructureTheContainerAndTheOnesInside));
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
    auto encoded = media_actions::encode_like(parent, session, media, choice->files, title,
                                              media_actions::shown_in(session, &like->root()));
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
        session.log(wwiser::LogLevel::Info, tx(Text::StructureSoundsAddedToContainerEncodedLike)
                                                .arg(container_id)
                                                .arg(added)
                                                .arg(media)
                                                .arg(static_cast<double>(timer.elapsed()) / 1000.0, 0, 'f', 1));
    }
}

void remove_sound(QWidget* parent, Session& session, const wwiser::Object& child) {
    const QString title = tx(Text::StructureRemoveFromContainer);
    const auto* container = sound_container(session, child);
    if (!container) {
        return;
    }
    if (wq::bank_children(*container).size() < 2) {
        QMessageBox::information(parent, title, tx(Text::StructureThisIsTheContainersOnlySound));
        return;
    }
    const auto id = wwiser::Hierarchy::id(child).value_or(0);
    const auto removed = wq::subtree(child.root(), id);
    const auto others = outside_references(session, *container, removed);
    const bool in_bank = std::ranges::any_of(
        others, [&child](const wwiser::Reference& reference) { return &reference.object->root() == &child.root(); });

    QString text = tx(Text::StructureRemoveQuestion).arg(object_title(child), object_title(*container));
    if (removed.size() > 1) {
        text += tx(Text::StructureTheObjectsInsideItGoToo).arg(removed.size() - 1);
    }
    text += tx(Text::StructureTheirWemLeaveTheBankIf);
    if (!others.empty()) {
        text += tx(Text::StructureOtherObjectsReferToWhatIs).arg(references_text(others));
    }
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::Yes | QMessageBox::No, parent);
    box.button(QMessageBox::Yes)->setText(tx(Text::StructureRemove));
    box.button(QMessageBox::No)->setText(tx(Text::CommonCancel));
    box.setDefaultButton(QMessageBox::No);
    QCheckBox drop(tx(Text::StructureRemoveTheseReferencesIn).arg(qs(child.root().filename())));
    drop.setToolTip(tx(Text::StructureActionsOnItAreRemovedTogether));
    drop.setChecked(true);
    if (in_bank) {
        box.setCheckBox(&drop);
    }
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    const auto container_id = wwiser::Hierarchy::id(*container).value_or(0);
    std::vector<wwiser::DroppedReference> dropped;
    if (const auto error = session.remove_variant(*container, child, in_bank && drop.isChecked(), &dropped)) {
        QMessageBox::warning(parent, title, *error);
        return;
    }
    QString report = tx(Text::CommonRemovedFromContainer).arg(id).arg(container_id);
    if (!dropped.empty()) {
        report += QStringLiteral(": ") + dropped_summary(dropped);
    }
    session.log(wwiser::LogLevel::Info, report);
}

std::vector<std::int64_t> container_media(const wwiser::Object& container) {
    std::vector<std::int64_t> media;
    for (const auto* child : wq::bank_children(container)) {
        const auto sources = wwiser::Hierarchy::sources(*child);
        if (!sources.empty()) {
            media.push_back(sources.front().source_id);
        }
    }
    return media;
}

void replace_in_order(QWidget* parent, Session& session, const wwiser::Object& container, const QStringList& files) {
    const QString title = tx(Text::StructureReplaceSoundsInOrder);
    const auto media = container_media(container);
    if (media.empty()) {
        QMessageBox::information(parent, title, tx(Text::StructureTheContainerHasNoSoundsWith));
        return;
    }
    const QStringList chosen =
        files.isEmpty()
            ? media_actions::choose_sounds(
                  parent, tx(Text::StructureSoundsForInOrderUpTo).arg(object_title(container)).arg(media.size()))
            : files;
    std::vector<media_actions::FileForWem> replacements;
    for (std::size_t i = 0; i < media.size() && i < static_cast<std::size_t>(chosen.size()); ++i) {
        replacements.push_back({media[i], chosen[static_cast<int>(i)]});
    }
    media_actions::replace_each(parent, session, replacements, title,
                                media_actions::shown_in(session, &container.root()));
}

void replace_all(QWidget* parent, Session& session, const wwiser::Object& container, const QString& file) {
    std::vector<media_actions::FileForWem> replacements;
    for (const auto id : container_media(container)) {
        replacements.push_back({id, file});
    }
    media_actions::replace_each(parent, session, replacements, tx(Text::StructureReplaceAllSoundsOfTheContainer),
                                media_actions::shown_in(session, &container.root()));
}

void move_child(QWidget* parent, Session& session, const wwiser::Object& child, const wwiser::Object& to,
                std::int64_t shown, QPoint at) {
    std::optional<std::int64_t> switch_id;
    if (wq::container_kind(to) == wq::ContainerKind::Switch) {
        QMenu menu(parent);
        menu.addSection(tx(Text::StructureWhichSwitchPlaysIt).arg(object_title(child)));
        for (const auto& group : wq::switch_groups(to)) {
            menu.addAction(switch_name(group))->setData(QVariant::fromValue<qint64>(group.id));
        }
        menu.addAction(tx(Text::StructureNoSwitch))->setData(QVariant::fromValue<qint64>(0));
        menu.addSeparator();
        menu.addAction(tx(Text::CommonCancel));
        const QAction* chosen = menu.exec(at);
        if (!chosen || !chosen->data().isValid()) {
            return;
        }
        if (const auto id = chosen->data().toLongLong(); id != 0) {
            switch_id = id;
        }
    }
    if (const auto error = session.move_child(child, to, switch_id, shown)) {
        QMessageBox::warning(parent, tx(Text::StructureMoveTitle), *error);
    }
}

void dropped(QWidget* parent, Session& session, const wwiser::Object* object, std::optional<std::int64_t> media,
             const QStringList& files, QPoint at) {
    if (files.isEmpty()) {
        return;
    }
    if (!object || !wq::takes_sounds(*object)) {
        if (media && files.size() == 1) {
            media_actions::replace_with(parent, session, *media, files.front(),
                                        media_actions::shown_in(session, object ? &object->root() : nullptr));
        }
        return;
    }
    const auto ids = container_media(*object);
    QMenu menu(parent);
    QString add = add_text(*object);
    add.chop(1);  // "…": the dialog follows anyway
    const QAction* add_action =
        menu.addAction(icons::get(QStringLiteral("add")), QStringLiteral("%1 (%2)…").arg(add).arg(files.size()));
    const QAction* replace_one = nullptr;
    const QAction* in_order = nullptr;
    const QAction* all = nullptr;
    if (ids.size() == 1 && files.size() == 1) {
        replace_one =
            menu.addAction(icons::get(QStringLiteral("replace")), tx(Text::CommonReplaceWemId).arg(ids.front()));
    } else if (!ids.empty()) {
        const auto count = std::min<std::size_t>(ids.size(), static_cast<std::size_t>(files.size()));
        in_order = menu.addAction(icons::get(QStringLiteral("replace")),
                                  tx(Text::StructureReplaceSoundsInOrderOf).arg(count).arg(ids.size()));
        if (files.size() == 1) {
            all = menu.addAction(icons::get(QStringLiteral("replace")),
                                 tx(Text::StructureReplaceAllSoundsWithThisFile).arg(ids.size()));
        }
    }
    menu.addSeparator();
    menu.addAction(tx(Text::CommonCancel));
    // Run after the menu is closed: an edit rebuilds the views.
    const QAction* chosen = menu.exec(at);
    if (!chosen) {
        return;
    }
    if (chosen == add_action) {
        add_sounds(parent, session, *object, files);
    } else if (chosen == replace_one) {
        media_actions::replace_with(parent, session, ids.front(), files.front(),
                                    media_actions::shown_in(session, &object->root()));
    } else if (chosen == in_order) {
        replace_in_order(parent, session, *object, files);
    } else if (chosen == all) {
        replace_all(parent, session, *object, files.front());
    }
}

}  // namespace wq::gui::structure_actions
