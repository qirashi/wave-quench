#pragma once

#include "core/event_tree.h"

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <QIcon>
#include <QString>

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// How the views show a HIRC object: icon, color and kind in words, and the
// category of the explorer it goes to.

namespace wq::gui {

enum class Category : std::uint8_t {
    Events,   // events and dialogue events
    Sounds,   // actor-mixers, containers, sounds
    Music,    // interactive music
    Buses,    // buses and audio devices
    Other,    // states, attenuations, effects, modulators...
    Actions,  // shown under their events only
};

Category object_category(const wwiser::Object& object);
QString category_title(Category category);
// The objects of a category in a bank whose parent is elsewhere: the top of
// its tree.
std::vector<const wwiser::Object*> top_objects(const wwiser::Hierarchy& hierarchy, const wwiser::Root& bank,
                                               Category category);
bool is_top(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object);
QIcon category_icon(Category category);

QIcon object_icon(const wwiser::Object& object);
// "Random-контейнер", "Звук", "Действие Play"...
QString object_kind_text(const wwiser::Object& object);
// Its name, else "#<id>", else its kind.
QString object_title(const wwiser::Object& object);
QString bank_title(const wwiser::Root& bank);
std::optional<std::int64_t> object_id(const wwiser::Object& object);
// A switch, state, game parameter... by the loaded names, else "#<id>".
QString named_id(const wwiser::Names* names, std::int64_t id);

// The .wem the object plays, directly or through its children; each once.
std::vector<std::int64_t> media_ids(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object);

// "<source stem> [<id>.wem]" from loaded reports, else "<id>.wem".
QString media_title(const wwiser::Names* names, std::int64_t id, std::string_view language = {});
// Original relative .wav path from loaded reports, empty if unknown.
QString media_source_path(const wwiser::Names* names, std::int64_t id, std::string_view language = {});

QIcon media_icon();
QIcon bank_icon();
QIcon folder_icon();
QIcon package_icon();

}  // namespace wq::gui
