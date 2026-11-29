#include "core/object_search.h"

#include "core/bank_view.h"
#include "core/music.h"
#include "core/object_params.h"

#include <wwiser/finder.h>
#include <wwiser/value.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace wq {
namespace {

constexpr int kMaxDepth = 64;  // a broken parent chain doesn't loop forever

std::optional<double> number_of(const wwiser::FieldRef& field) {
    return field ? wwiser::as_number(field.value()) : std::nullopt;
}

// The loop count of a sound (Loop) or of the rounds of a Random/Sequence
// container (sLoopCount), when it isn't 1 or is random.
std::optional<SearchHit> loop_hit(const wwiser::Object& object) {
    if (object.name() == "CAkRanSeqCntr") {
        const wwiser::FieldRef field = initial_values(object).value("sLoopCount");
        const auto loops = number_of(field);
        if (loops && *loops != 1) {
            return SearchHit{&object, field, loops};
        }
        return std::nullopt;
    }
    for (const ObjectParam& param : object_params(object, "Loop")) {
        if (!param.property) {
            continue;
        }
        const auto loops = number_of(param.value);
        if ((loops && *loops != 1) || param.min) {
            return SearchHit{&object, param.value, loops ? loops : param.fallback};
        }
    }
    return std::nullopt;
}

// The first item of a music playlist that loops, the playlist itself first.
std::optional<std::int64_t> playlist_loop(const PlaylistItem& item) {
    if (item.loop != 1 || item.loop_min != 0 || item.loop_max != 0) {
        return item.loop;
    }
    for (const PlaylistItem& child : item.children) {
        if (const auto loop = playlist_loop(child)) {
            return loop;
        }
    }
    return std::nullopt;
}

std::optional<SearchHit> music_loop_hit(const wwiser::Object& object) {
    if (object.name() != "CAkMusicRanSeqCntr") {
        return std::nullopt;
    }
    const auto playlist = read_music_playlist(initial_values(object));
    const auto loop = playlist ? playlist_loop(*playlist) : std::nullopt;
    if (!loop) {
        return std::nullopt;
    }
    return SearchHit{&object, {}, static_cast<double>(*loop)};
}

wwiser::FieldRef bus_field(const wwiser::Object& object) {
    return wwiser::find_value(object, "OverrideBusId");
}

// The buses of the objects looked at, parents mostly: many children share one.
using BusCache = std::unordered_map<const wwiser::Object*, std::int64_t>;

std::int64_t own_bus(const wwiser::Object& object, BusCache& cache) {
    if (const auto found = cache.find(&object); found != cache.end()) {
        return found->second;
    }
    const wwiser::FieldRef field = bus_field(object);
    const std::int64_t bus = field ? field.int_value() : 0;
    cache.emplace(&object, bus);
    return bus;
}

std::optional<SearchHit> bus_hit(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object,
                                 const SearchQuery& query, BusCache& cache) {
    if (wwiser::Hierarchy::is_bus(object) || !has_object_params(object) || has_modulator_params(object)) {
        return std::nullopt;
    }
    if (const auto bus = own_bus(object, cache); bus != 0 || !query.inherited) {
        if (bus == query.bus) {
            return SearchHit{&object, bus_field(object)};
        }
        return std::nullopt;
    }
    const wwiser::Object* parent = hierarchy.parent(object);
    for (int depth = 0; parent && depth < kMaxDepth; ++depth, parent = hierarchy.parent(*parent)) {
        if (const auto bus = own_bus(*parent, cache); bus != 0) {
            return bus == query.bus ? std::optional(SearchHit{&object, {}, std::nullopt, parent}) : std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<SearchHit> storage_hit(const wwiser::Object& object, const SearchQuery& query) {
    SearchHit hit{&object};
    for (const auto& source : wwiser::Hierarchy::sources(object)) {
        if (source.storage == query.storage) {
            hit.media.push_back(source.source_id);
        }
    }
    return hit.media.empty() ? std::nullopt : std::optional(hit);
}

bool compares(double value, const SearchQuery& query) {
    const double tolerance = 1e-6 * std::max(1.0, std::abs(query.number));
    switch (query.compare) {
        case Compare::InBank: return true;
        case Compare::Equal: return std::abs(value - query.number) <= tolerance;
        case Compare::NotEqual: return std::abs(value - query.number) > tolerance;
        case Compare::Greater: return value > query.number + tolerance;
        case Compare::Less: return value < query.number - tolerance;
        case Compare::Any: return true;
    }
    return false;
}

// Each field of a repeated setting (auxID 1-4) is checked: the first that
// matches is the hit.
std::optional<SearchHit> property_hit(const wwiser::Object& object, const SearchQuery& query) {
    if (!has_object_params(object)) {
        return std::nullopt;
    }
    for (const ObjectParam& param : object_params(object, query.property)) {
        const bool in_bank = param.value || param.min;
        if (query.compare == Compare::InBank) {
            if (in_bank) {
                return SearchHit{&object, param.value, number_of(param.value)};
            }
            continue;
        }
        const auto value = param.value ? number_of(param.value) : param.fallback;
        if (value && compares(*value, query)) {
            return SearchHit{&object, param.value, value};
        }
    }
    return std::nullopt;
}

std::optional<SearchHit> hit_of(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object,
                                const SearchQuery& query, BusCache& buses) {
    switch (query.kind) {
        case SearchKind::Loop: {
            auto hit =
                has_object_params(object) && !wwiser::Hierarchy::is_bus(object) ? loop_hit(object) : std::nullopt;
            return hit ? hit : music_loop_hit(object);
        }
        case SearchKind::Bus: return bus_hit(hierarchy, object, query, buses);
        case SearchKind::Storage: return storage_hit(object, query);
        case SearchKind::Property: return property_hit(object, query);
    }
    return std::nullopt;
}

}  // namespace

std::vector<SearchHit> search_objects(const wwiser::Hierarchy& hierarchy, const SearchQuery& query) {
    std::vector<SearchHit> hits;
    BusCache buses;
    for (const wwiser::Object* object : hierarchy.objects()) {
        if (auto hit = hit_of(hierarchy, *object, query, buses)) {
            hits.push_back(std::move(*hit));
        }
    }
    return hits;
}

std::optional<SearchHit> search_object(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object,
                                       const SearchQuery& query) {
    BusCache buses;
    return hit_of(hierarchy, object, query, buses);
}

}  // namespace wq
