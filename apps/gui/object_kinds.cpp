#include "object_kinds.h"

#include "gui_text.h"
#include "qt_text.h"
#include "style.h"

#include "core/media_names.h"
#include "core/node_text.h"
#include "core/strings.h"
#include "icons/icons.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/names.h>

#include <algorithm>
#include <string_view>

namespace wq::gui {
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
        if (const auto* mode = wwiser::direct_field(*child, "eMode")) {
            return wwiser::as_int(mode->value()).value_or(0) == 1;
        }
    }
    return false;
}

std::string_view raw_media_source_wav(const wwiser::Names* names, std::int64_t id, std::string_view language) {
    if (!names) {
        return {};
    }
    if (const auto wav = names->source_wav(id, language); !wav.empty()) {
        return wav;
    }
    constexpr std::string_view kWav = ".wav";
    const wwiser::NameRow* row = names->row(id);
    if (!row) {
        return {};
    }
    if (row->guidname) {
        const std::string_view candidate(*row->guidname);
        if (candidate.size() > kWav.size() && wq::lowercase(candidate.substr(candidate.size() - kWav.size())) == kWav) {
            return candidate;
        }
    }
    for (const std::string_view candidate : row->guidnames) {
        if (candidate.size() > kWav.size() && wq::lowercase(candidate.substr(candidate.size() - kWav.size())) == kWav) {
            return candidate;
        }
    }
    return {};
}

}  // namespace

Category object_category(const wwiser::Object& object) {
    const std::string_view name = object.name();
    if (wwiser::Hierarchy::is_event(object)) {
        return Category::Events;
    }
    if (wwiser::Hierarchy::is_action(object)) {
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
        case Category::Events: return tx(Text::CommonEvents);
        case Category::Sounds: return tx(Text::KindSoundHierarchy);
        case Category::Music: return tx(Text::KindInteractiveMusic);
        case Category::Buses: return tx(Text::KindBusses);
        case Category::Other: return tx(Text::KindOther);
        case Category::Actions: return tx(Text::CommonActions);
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
    for (const auto* object : wwiser::hirc_items(bank)) {
        if (object_category(*object) == category && is_top(hierarchy, *object)) {
            objects.push_back(object);
        }
    }
    return objects;
}

QIcon category_icon(Category category) {
    switch (category) {
        case Category::Events: return icons::get(QStringLiteral("events"), colors::event);
        case Category::Sounds: return icons::get(QStringLiteral("mixer"), colors::container);
        case Category::Music: return icons::get(QStringLiteral("music"), colors::container);
        case Category::Buses: return icons::get(QStringLiteral("bus"), colors::action);
        case Category::Other: return icons::get(QStringLiteral("object"), colors::muted);
        case Category::Actions: return icons::get(QStringLiteral("action"), colors::action);
    }
    return {};
}

QIcon object_icon(const wwiser::Object& object) {
    const std::string_view name = object.name();
    if (wwiser::Hierarchy::is_event(object)) {
        return icons::get(QStringLiteral("events"), colors::event);
    }
    if (wwiser::Hierarchy::is_action(object)) {
        return icons::get(QStringLiteral("action"), colors::action);
    }
    if (name == "CAkSound"sv) {
        return icons::get(QStringLiteral("sound"), colors::sound);
    }
    if (name == "CAkMusicTrack"sv) {
        return icons::get(QStringLiteral("music"), colors::sound);
    }
    if (name == "CAkMusicSegment"sv) {
        return icons::get(QStringLiteral("music-segment"), colors::container);
    }
    if (name == "CAkMusicRanSeqCntr"sv) {
        return icons::get(QStringLiteral("music-playlist"), colors::container);
    }
    if (name == "CAkMusicSwitchCntr"sv) {
        return icons::get(QStringLiteral("music-switch"), colors::container);
    }
    if (is_music(name)) {
        return icons::get(QStringLiteral("music"), colors::container);
    }
    if (name == "CAkRanSeqCntr"sv) {
        return icons::get(is_sequence(object) ? QStringLiteral("sequence") : QStringLiteral("random"),
                          colors::container);
    }
    if (name == "CAkSwitchCntr"sv) {
        return icons::get(QStringLiteral("switch"), colors::container);
    }
    if (name == "CAkLayerCntr"sv) {
        return icons::get(QStringLiteral("blend"), colors::container);
    }
    if (name == "CAkActorMixer"sv) {
        return icons::get(QStringLiteral("mixer"), colors::container);
    }
    if (name == "CAkAuxBus"sv) {
        return icons::get(QStringLiteral("aux-bus"), colors::action);
    }
    if (object_category(object) == Category::Buses) {
        return icons::get(QStringLiteral("bus"), colors::action);
    }
    if (name == "CAkState"sv) {
        return icons::get(QStringLiteral("state"), colors::muted);
    }
    return icons::get(QStringLiteral("object"), colors::muted);
}

QString named_id(const wwiser::Names* names, std::int64_t id) {
    if (const auto* row = names ? names->row(id) : nullptr) {
        for (const auto* name : {&row->hashname, &row->guidname, &row->objpath, &row->path}) {
            if (*name && !(*name)->empty()) {
                return qs(**name);
            }
        }
    }
    if (const auto path = names ? names->object_path(id) : std::string_view{}; !path.empty()) {
        return qs(path);
    }
    return QStringLiteral("#%1").arg(id);
}

QString object_kind_text(const wwiser::Object& object) {
    const std::string_view name = object.name();
    if (name == "CAkEvent"sv) {
        return tx(Text::KindEvent);
    }
    if (name == "CAkDialogueEvent"sv) {
        return tx(Text::KindDialogueEvent);
    }
    if (wwiser::Hierarchy::is_action(object)) {
        const auto type = wq::action_type(object);
        return type.empty() ? tx(Text::CommonAction) : tx(Text::KindAction).arg(qs(type));
    }
    if (name == "CAkSound"sv) {
        return tx(Text::KindSound);
    }
    if (name == "CAkRanSeqCntr"sv) {
        return is_sequence(object) ? tx(Text::KindSequenceContainer) : tx(Text::KindRandomContainer);
    }
    if (name == "CAkSwitchCntr"sv) {
        return tx(Text::KindSwitchContainer);
    }
    if (name == "CAkLayerCntr"sv) {
        return tx(Text::KindBlendContainer);
    }
    if (name == "CAkActorMixer"sv) {
        return tx(Text::KindActorMixer);
    }
    if (name == "CAkMusicSegment"sv) {
        return tx(Text::KindMusicSegment);
    }
    if (name == "CAkMusicTrack"sv) {
        return tx(Text::KindMusicTrack);
    }
    if (name == "CAkMusicRanSeqCntr"sv) {
        return tx(Text::KindMusicPlaylist);
    }
    if (name == "CAkMusicSwitchCntr"sv) {
        return tx(Text::KindMusicSwitch);
    }
    if (name == "CAkBus"sv) {
        return tx(Text::CommonBus);
    }
    if (name == "CAkAuxBus"sv) {
        return tx(Text::KindAuxBus);
    }
    if (name == "CAkAttenuation"sv) {
        return tx(Text::CommonAttenuation);
    }
    if (name == "CAkState"sv) {
        return tx(Text::KindState);
    }
    if (name == "CAkFxShareSet"sv) {
        return tx(Text::KindEffectShareSet);
    }
    if (name == "CAkFxCustom"sv) {
        return tx(Text::KindEffect);
    }
    if (name == "CAkLFOModulator"sv) {
        return tx(Text::KindLfoModulator);
    }
    if (name == "CAkEnvelopeModulator"sv) {
        return tx(Text::KindEnvelopeModulator);
    }
    if (name == "CAkTimeModulator"sv) {
        return tx(Text::KindTimeModulator);
    }
    return qs(wq::object_kind(object));
}

std::optional<std::int64_t> object_id(const wwiser::Object& object) {
    const auto* field = wwiser::Hierarchy::id_field(object);
    return field ? wwiser::as_int(field->value()) : std::nullopt;
}

QString object_title(const wwiser::Object& object) {
    if (wwiser::Hierarchy::is_action(object)) {
        const auto type = wq::action_type(object);
        if (!type.empty()) {
            return qs(type);
        }
    }
    const auto name = wq::object_name(object);
    if (!name.empty()) {
        return qs(name);
    }
    const auto id = object_id(object);
    if (!id) {
        return qs(wq::object_kind(object));
    }
    if (const auto source = wq::sound_source_name(object); !source.empty()) {
        return QStringLiteral("%1 [#%2]").arg(qs(source)).arg(*id);
    }
    // objects of "Other" share one icon and have random ids: the kind tells them apart
    if (object_category(object) == Category::Other) {
        const auto plugin = wq::effect_plugin(object);
        return QStringLiteral("%1 #%2").arg(plugin.empty() ? object_kind_text(object) : qs(plugin)).arg(*id);
    }
    return QStringLiteral("#%1").arg(*id);
}

QString bank_title(const wwiser::Root& bank) {
    const auto name = bank.bank_name();
    const auto id = bank.id();
    const auto* names = bank.names();
    if (id && names && name == std::to_string(*id)) {
        if (const auto* row = names->row(*id); row && row->hashname) {
            return QStringLiteral("%1 [%2]").arg(qs(*row->hashname), qs(bank.filename()));
        }
    }
    return qs(bank.filename());
}

QString media_source_path(const wwiser::Names* names, std::int64_t id, std::string_view language) {
    const auto wav = raw_media_source_wav(names, id, language);
    return wav.empty() ? QString() : qs(wav);
}

QString media_title(const wwiser::Names* names, std::int64_t id, std::string_view language) {
    constexpr std::string_view kWav = ".wav";
    const auto wav = raw_media_source_wav(names, id, language);
    if (!wav.empty()) {
        std::string stem = wq::last_part(std::string(wav));
        if (stem.size() > kWav.size() &&
            wq::lowercase(std::string_view(stem).substr(stem.size() - kWav.size())) == kWav) {
            stem.resize(stem.size() - kWav.size());
        }
        if (!stem.empty()) {
            return QStringLiteral("%1 [%2.wem]").arg(qs(stem)).arg(id);
        }
    }
    return QStringLiteral("%1.wem").arg(id);
}

QIcon media_icon() {
    return icons::get(QStringLiteral("wem"), colors::muted);
}

QIcon bank_icon() {
    return icons::get(QStringLiteral("library"));
}

QIcon folder_icon() {
    return icons::get(QStringLiteral("folder"), colors::muted);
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

std::string_view raw_media_source_wav(const wwiser::Names* names, std::int64_t id, std::string_view language) {
    if (!names) {
        return {};
    }
    if (const auto wav = names->source_wav(id, language); !wav.empty()) {
        return wav;
    }
    constexpr std::string_view kWav = ".wav";
    const wwiser::NameRow* row = names->row(id);
    if (!row) {
        return {};
    }
    if (row->guidname) {
        const std::string_view candidate(*row->guidname);
        if (candidate.size() > kWav.size() && wq::lowercase(candidate.substr(candidate.size() - kWav.size())) == kWav) {
            return candidate;
        }
    }
    for (const std::string_view candidate : row->guidnames) {
        if (candidate.size() > kWav.size() && wq::lowercase(candidate.substr(candidate.size() - kWav.size())) == kWav) {
            return candidate;
        }
    }
    return {};
}

}  // namespace wq::gui
