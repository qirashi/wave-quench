#pragma once

#include <wwiser/node.h>

#include <QPoint>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>
#include <vector>

class QWidget;

// Sounds of Random/Sequence, Switch and Blend containers from any view
// (core/variants.h): the dialogs, the encoding and the report in the log.
// The edits parse the bank again: call them queued from a view of it.

namespace wq::gui {

class Session;

namespace structure_actions {

// The Random/Sequence, Switch or Blend container of a child, or nullptr.
const wwiser::Object* sound_container(const Session& session, const wwiser::Object& child);
// "Добавить варианты…", "Добавить звуки…" or "Добавить слои…".
QString add_text(const wwiser::Object& container);
// The add dialog with `files` (more can be chosen there), then each file a
// new sound of the container, encoded like the sound it copies.
void add_sounds(QWidget* parent, Session& session, const wwiser::Object& container, const QStringList& files = {});
// After a confirmation that names what goes with it (its descendants and
// their .wem) and what else refers to it, with an option to drop those
// references in its bank.
void remove_sound(QWidget* parent, Session& session, const wwiser::Object& child);

// The .wem of the sounds of the container, in the order of its children.
std::vector<std::int64_t> container_media(const wwiser::Object& container);
// Files chosen in a dialog, or `files`, in place of the .wem of the sounds
// of the container: the first file for the first sound, and so on.
void replace_in_order(QWidget* parent, Session& session, const wwiser::Object& container,
                      const QStringList& files = {});
// One file for every .wem of the sounds of the container.
void replace_all(QWidget* parent, Session& session, const wwiser::Object& container, const QString& file);

// What to do with sounds dropped on a row: a .wem row takes a single file at
// once; on a container a menu at `at` offers to add them or to replace its
// sounds.
void dropped(QWidget* parent, Session& session, const wwiser::Object* object, std::optional<std::int64_t> media,
             const QStringList& files, QPoint at);

// A child dragged to another container or actor-mixer of its bank: a Switch
// container asks at `at` which switch plays it. `shown`: the object to show
// after the edit.
void move_child(QWidget* parent, Session& session, const wwiser::Object& child, const wwiser::Object& to,
                std::int64_t shown, QPoint at);

}  // namespace structure_actions
}  // namespace wq::gui
