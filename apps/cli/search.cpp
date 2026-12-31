// wave-quench-cli search: find HIRC objects by loop, bus, storage, or property.

#include "commands.h"

#include "core/node_text.h"
#include "core/object_search.h"
#include "core/property_table.h"
#include "core/strings.h"

#include <wwiser/errors.h>
#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/value.h>

#include <charconv>
#include <cmath>
#include <cstdint>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace wq::cli {
namespace {

std::optional<std::int64_t> parse_id_text(std::string_view text) {
    std::uint32_t id = 0;
    const bool hex = text.starts_with("0x") || text.starts_with("0X");
    const auto* first = text.data() + (hex ? 2 : 0);
    const auto* last = text.data() + text.size();
    const auto [end, error] = std::from_chars(first, last, id, hex ? 16 : 10);
    if (error != std::errc{} || end != last) {
        return std::nullopt;
    }
    return id;
}

std::int64_t resolve_bus(const wq::Workspace& workspace, std::string_view target) {
    if (const auto id = parse_id_text(target)) {
        return *id;
    }
    const auto needle = wq::lowercase(target);
    std::optional<std::int64_t> match;
    for (const auto* object : workspace.hierarchy().objects()) {
        if (!wwiser::Hierarchy::is_bus(*object)) {
            continue;
        }
        const auto name = wq::object_name(*object);
        if (name.empty() || wq::lowercase(name) != needle) {
            continue;
        }
        const auto id = wwiser::Hierarchy::id(*object);
        if (!id) {
            continue;
        }
        if (match && *match != *id) {
            throw wwiser::Error(std::format("ambiguous bus name: {} (use numeric ID)", target));
        }
        match = *id;
    }
    if (match) {
        return *match;
    }
    const auto hashed = static_cast<std::int64_t>(wwiser::fnv::hash(std::string(target)));
    if (const auto* bus = workspace.hierarchy().object(hashed); bus && wwiser::Hierarchy::is_bus(*bus)) {
        return hashed;
    }
    throw wwiser::Error(std::format("unknown bus: {} (use numeric ID or load Init.bnk)", target));
}

std::optional<wwiser::MediaStorage> parse_storage(std::string_view target) {
    const auto lower = wq::lowercase(target);
    if (lower == "bank") {
        return wwiser::MediaStorage::Bank;
    }
    if (lower == "prefetch") {
        return wwiser::MediaStorage::Prefetch;
    }
    if (lower == "streamed") {
        return wwiser::MediaStorage::Streamed;
    }
    return std::nullopt;
}

double parse_property_number(const wq::PropertyInfo& info, std::string_view text) {
    const auto& spec = info.edit;
    if (spec.editor == wq::Editor::Flag) {
        const auto lower = wq::lowercase(text);
        if (lower == "true" || lower == "on" || lower == "1") {
            return static_cast<double>(spec.flag_on);
        }
        if (lower == "false" || lower == "off" || lower == "0") {
            return 0.0;
        }
        throw wwiser::Error("expected true/false or 1/0");
    }
    if (spec.editor == wq::Editor::Choice) {
        for (const auto& choice : spec.choices) {
            if (choice.name == text) {
                return static_cast<double>(choice.value);
            }
        }
    }
    if (spec.editor == wq::Editor::Bus || spec.editor == wq::Editor::AuxBus || info.integer) {
        if (const auto id = parse_id_text(text)) {
            return static_cast<double>(*id);
        }
    }
    double value = 0;
    const auto* last = text.data() + text.size();
    const auto [end, error] = std::from_chars(text.data(), last, value);
    if (error != std::errc{} || end != last || !std::isfinite(value)) {
        throw wwiser::Error(std::format("invalid numeric value: {}", text));
    }
    return value;
}

std::string object_label(const wwiser::Object& object) {
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    const auto name = wq::object_name(object);
    return name.empty() ? std::format("{} {}", wq::object_kind(object), id)
                        : std::format("{} {} {}", wq::object_kind(object), id, name);
}

std::string format_detail(const wq::SearchQuery& query, const wq::SearchHit& hit) {
    switch (query.kind) {
        case wq::SearchKind::Loop: {
            std::string value =
                hit.number && *hit.number == 0 ? "loop=infinite" : std::format("loop={}", hit.number.value_or(0));
            if (!hit.field) {
                value += " (random)";
            }
            return value;
        }
        case wq::SearchKind::Bus: {
            std::string text = std::format("bus={}", query.bus);
            if (hit.from) {
                text += std::format(" (inherited from {})", object_label(*hit.from));
            }
            return text;
        }
        case wq::SearchKind::Storage: {
            std::string list;
            for (const auto id : hit.media) {
                list += std::format("{}{}.wem", list.empty() ? "" : ", ", id);
            }
            return std::format("{}: {}", wq::storage_name(query.storage), list);
        }
        case wq::SearchKind::Property: {
            if (hit.field) {
                return std::format("{}={}", query.property, wwiser::python_str(hit.field.value()));
            }
            return std::format("{}={} (default)", query.property, hit.number.value_or(0));
        }
    }
    return {};
}

}  // namespace

int search(const wq::Workspace& workspace, const Options& options) {
    if (!options.search_kind) {
        return usage();
    }
    wq::SearchQuery query;
    query.kind = *options.search_kind;
    switch (query.kind) {
        case wq::SearchKind::Loop: break;
        case wq::SearchKind::Bus:
            query.bus = resolve_bus(workspace, options.search_target);
            query.inherited = options.search_inherited;
            break;
        case wq::SearchKind::Storage: {
            const auto storage = parse_storage(options.search_target);
            if (!storage) {
                return usage();
            }
            query.storage = *storage;
            break;
        }
        case wq::SearchKind::Property: {
            const auto* info = wq::property_info(options.search_target);
            if (!info) {
                info = wq::modulator_property_info(options.search_target);
            }
            if (!info) {
                throw wwiser::Error(std::format("unknown property: {}", options.search_target));
            }
            query.property = std::string(info->name);
            query.compare = options.search_compare.value_or(wq::Compare::InBank);
            if (query.compare != wq::Compare::InBank && query.compare != wq::Compare::Any) {
                if (!options.search_value) {
                    return usage();
                }
                query.number = parse_property_number(*info, *options.search_value);
            }
            break;
        }
    }

    const auto hits = wq::search_objects(workspace.hierarchy(), query);
    for (const auto& hit : hits) {
        std::cout << std::format("{}\t{}\t{}\n", hit.object->root().filename(), object_label(*hit.object),
                                 format_detail(query, hit));
    }
    std::cout << std::format("{} found\n", hits.size());
    return hits.empty() ? 1 : 0;
}

}  // namespace wq::cli
