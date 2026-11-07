#include "object_kinds.hpp"

#include "icons.hpp"
#include "qt_text.hpp"
#include "style.hpp"

#include "core/media.hpp"
#include "core/node_text.hpp"

#include <algorithm>
#include <string_view>

namespace wwgui {
namespace {

using namespace std::string_view_literals;

bool is_music(std::string_view name) {
    return name.starts_with("CAkMusic");
}

// eMode of a random/sequence container: 0 random, 1 sequence.
bool is_sequence(const wwiser::Object& container) {
    for (const auto& child : container.children()) {
        if (child->kind() != wwiser::NodeKind::Object) {
            continue;
        }
        if (const auto* mode = wwtools::direct_field(*child, "eMode")) {
            return wwiser::as_int(mode->value()).value_or(0) == 1;
        }
    }
    return false;
}

}  // namespace

bool is_event(const wwiser::Object& object) {
    return object.name() == "CAkEvent"sv || object.name() == "CAkDialogueEvent"sv;
}

bool is_action(const wwiser::Object& object) {
    return object.name().starts_with("CAkAction");
}

Category object_category(const wwiser::Object& object) {
    const std::string_view name = object.name();
    if (is_event(object)) {
        return Category::Events;
    }
    if (is_action(object)) {
        return Category::Actions;
    }
    if (is_music(name)) {
        return Category::Music;
    }
    if (name == "CAkActorMixer"sv || name == "CAkRanSeqCntr"sv || name == "CAkSwitchCntr"sv ||
        name == "CAkLayerCntr"sv || name == "CAkSound"sv) {
        return Category::Sounds;
    }
    if (name == "CAkBus"sv || name == "CAkAuxBus"sv || name == "CAkAudioDevice"sv) {
        return Category::Buses;
    }
    return Category::Other;
}

QString category_title(Category category) {
    switch (category) {
        case Category::Events: return QObject::tr("События");
        case Category::Sounds: return QObject::tr("Иерархия звуков");
        case Category::Music: return QObject::tr("Интерактивная музыка");
        case Category::Buses: return QObject::tr("Шины");
        case Category::Other: return QObject::tr("Прочее");
        case Category::Actions: return QObject::tr("Действия");
    }
    return {};
}

bool is_top(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object) {
    const auto* parent = hierarchy.parent(object);
    return !parent || &parent->root() != &object.root() || object_category(*parent) != object_category(object);
}

std::vector<const wwiser::Object*> top_objects(const wwiser::Hierarchy& hierarchy, const wwiser::Root& bank,
                                               Category category) {
    std::vector<const wwiser::Object*> objects;
    for (const auto* object : wwtools::hirc_items(bank)) {
        if (object_category(*object) == category && is_top(hierarchy, *object)) {
            objects.push_back(object);
        }
    }
    return objects;
}

QIcon category_icon(Category category) {
    switch (category) {
        case Category::Events: return icons::get(QStringLiteral("events"), colors::event());
        case Category::Sounds: return icons::get(QStringLiteral("mixer"), colors::container());
        case Category::Music: return icons::get(QStringLiteral("music"), colors::container());
        case Category::Buses: return icons::get(QStringLiteral("bus"), colors::action());
        case Category::Other: return icons::get(QStringLiteral("object"), colors::muted());
        case Category::Actions: return icons::get(QStringLiteral("action"), colors::action());
    }
    return {};
}

QIcon object_icon(const wwiser::Object& object) {
    const std::string_view name = object.name();
    if (is_event(object)) {
        return icons::get(QStringLiteral("events"), colors::event());
    }
    if (is_action(object)) {
        return icons::get(QStringLiteral("action"), colors::action());
    }
    if (name == "CAkSound"sv) {
        return icons::get(QStringLiteral("sound"), colors::sound());
    }
    if (name == "CAkMusicTrack"sv) {
        return icons::get(QStringLiteral("music"), colors::sound());
    }
    if (is_music(name)) {
        return icons::get(QStringLiteral("music"), colors::container());
    }
    if (name == "CAkRanSeqCntr"sv) {
        return icons::get(is_sequence(object) ? QStringLiteral("sequence") : QStringLiteral("random"),
                          colors::container());
    }
    if (name == "CAkSwitchCntr"sv) {
        return icons::get(QStringLiteral("switch"), colors::container());
    }
    if (name == "CAkLayerCntr"sv) {
        return icons::get(QStringLiteral("blend"), colors::container());
    }
    if (name == "CAkActorMixer"sv) {
        return icons::get(QStringLiteral("mixer"), colors::container());
    }
    if (object_category(object) == Category::Buses) {
        return icons::get(QStringLiteral("bus"), colors::action());
    }
    if (name == "CAkState"sv) {
        return icons::get(QStringLiteral("state"), colors::muted());
    }
    return icons::get(QStringLiteral("object"), colors::muted());
}

QString object_kind_text(const wwiser::Object& object) {
    const std::string_view name = object.name();
    if (name == "CAkEvent"sv) {
        return QObject::tr("Событие");
    }
    if (name == "CAkDialogueEvent"sv) {
        return QObject::tr("Диалоговое событие");
    }
    if (is_action(object)) {
        const auto type = wwtools::action_type(object);
        return type.empty() ? QObject::tr("Действие") : QObject::tr("Действие %1").arg(qs(type));
    }
    if (name == "CAkSound"sv) {
        return QObject::tr("Звук");
    }
    if (name == "CAkRanSeqCntr"sv) {
        return is_sequence(object) ? QObject::tr("Sequence-контейнер") : QObject::tr("Random-контейнер");
    }
    if (name == "CAkSwitchCntr"sv) {
        return QObject::tr("Switch-контейнер");
    }
    if (name == "CAkLayerCntr"sv) {
        return QObject::tr("Blend-контейнер");
    }
    if (name == "CAkActorMixer"sv) {
        return QObject::tr("Actor-Mixer");
    }
    if (name == "CAkMusicSegment"sv) {
        return QObject::tr("Музыкальный сегмент");
    }
    if (name == "CAkMusicTrack"sv) {
        return QObject::tr("Музыкальная дорожка");
    }
    if (name == "CAkMusicRanSeqCntr"sv) {
        return QObject::tr("Музыкальный плейлист");
    }
    if (name == "CAkMusicSwitchCntr"sv) {
        return QObject::tr("Музыкальный switch");
    }
    if (name == "CAkBus"sv) {
        return QObject::tr("Шина");
    }
    if (name == "CAkAuxBus"sv) {
        return QObject::tr("Aux-шина");
    }
    if (name == "CAkAttenuation"sv) {
        return QObject::tr("Затухание");
    }
    if (name == "CAkState"sv) {
        return QObject::tr("State");
    }
    return qs(wwtools::object_kind(object));
}

std::optional<std::int64_t> object_id(const wwiser::Object& object) {
    const auto* field = wwtools::id_field(object);
    return field ? wwiser::as_int(field->value()) : std::nullopt;
}

QString object_title(const wwiser::Object& object) {
    if (is_action(object)) {
        const auto type = wwtools::action_type(object);
        if (!type.empty()) {
            return qs(type);
        }
    }
    const auto name = wwtools::object_name(object);
    if (!name.empty()) {
        return qs(name);
    }
    const auto id = object_id(object);
    return id ? QStringLiteral("#%1").arg(*id) : qs(wwtools::object_kind(object));
}

QIcon media_icon() {
    return icons::get(QStringLiteral("wem"), colors::muted());
}

QIcon bank_icon() {
    return icons::get(QStringLiteral("library"));
}

QIcon folder_icon() {
    return icons::get(QStringLiteral("folder"), colors::muted());
}

QIcon package_icon() {
    return icons::get(QStringLiteral("package"));
}

std::vector<std::int64_t> media_ids(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object) {
    std::vector<std::int64_t> ids;
    for (const auto& ref : hierarchy.media(object)) {
        if (std::ranges::find(ids, ref.source_id) == ids.end()) {
            ids.push_back(ref.source_id);
        }
    }
    return ids;
}

}  // namespace wwgui
