#include "commands.h"
#include "common.h"
#include "core/object_params.h"
#include "core/prop_edit.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include <charconv>
#include <cmath>
#include <iostream>
#include <limits>
#include <unordered_set>

namespace wq::cli {

namespace {

std::int64_t integer_value(std::string_view text) {
    std::int64_t value = 0;
    const bool hex = text.starts_with("0x") || text.starts_with("0X");
    const auto* end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data() + (hex ? 2 : 0), end, value, hex ? 16 : 10);
    if (parsed.ec != std::errc{} || parsed.ptr != end) throw wwiser::Error("invalid integer value");
    return value;
}

wwiser::FieldValue property_value(const ObjectParam& p, std::string_view text) {
    const auto& spec = p.info->edit;
    if (spec.editor == Editor::Flag) {
        if (text == "true" || text == "on" || text == "1") return spec.flag_on;
        if (text == "false" || text == "off" || text == "0") return std::int64_t{0};
        throw wwiser::Error("expected true/false or 1/0");
    }
    if (spec.editor == Editor::Choice) {
        for (const auto& choice : spec.choices) if (choice.name == text) return choice.value;
        const auto value = integer_value(text);
        if (!spec.choice(value)) throw wwiser::Error("unknown choice; use --list --verbose");
        return value;
    }
    if (spec.editor == Editor::Bus || spec.editor == Editor::AuxBus) {
        const auto value = integer_value(text);
        if (value < 0 || value > std::numeric_limits<std::uint32_t>::max()) throw wwiser::Error("invalid bus ID");
        return value;
    }
    const bool is_float_field =
        !p.property && p.value &&
        (p.value.field().type() == wwiser::FieldType::F32 || p.value.field().type() == wwiser::FieldType::D64 ||
         p.value.field().type() == wwiser::FieldType::Uni);
    if (p.info->integer || (!p.property && p.value && !is_float_field)) {
        const auto value = integer_value(text);
        if (spec.range && !spec.range->contains(static_cast<double>(value))) {
            throw wwiser::Error("value outside range");
        }
        if (p.info->integer && !spec.range && (value < 0 || value > std::numeric_limits<std::uint32_t>::max())) {
            throw wwiser::Error("value outside range");
        }
        return value;
    }
    double value = 0;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value))
        throw wwiser::Error("invalid numeric value");
    if (spec.range && !spec.range->contains(value)) throw wwiser::Error("value outside range");
    return value;
}

std::vector<ObjectParam> resolve_param(const wwiser::Object& object, std::string_view name) {
    auto params = object_params(object, name);
    const PropOwner owner = wwiser::Hierarchy::is_bus(object) ? PropOwner::Bus : PropOwner::Audio;
    if (params.size() == 1 && params.front().property && params.front().info && !params.front().fallback) {
        params.front().fallback = params.front().info->default_for(owner);
    }
    if (!params.empty()) {
        return params;
    }
    if (!value_bundle(object)) {
        return params;
    }
    const PropertyInfo* info = has_modulator_params(object) ? modulator_property_info(name) : property_info(name);
    if (!info || info->source != PropSource::Bundle || !property_id(object, info->name)) {
        return params;
    }
    ObjectParam absent{info->group, std::string(info->name), true, {}, nullptr, nullptr, info->default_for(owner), info};
    params.push_back(std::move(absent));
    return params;
}

void print_param(const ObjectParam& p, bool verbose) {
    std::cout << p.name << "=";
    if (p.value) std::cout << wwiser::python_str(p.value.value());
    else if (p.fallback) std::cout << *p.fallback << " (default)";
    if (verbose && p.info) {
        const auto& spec = p.info->edit;
        const char* type = "number";
        switch (spec.editor) {
            case Editor::Number: type = p.info->integer ? "integer" : "number"; break;
            case Editor::Flag: type = "flag"; break;
            case Editor::Choice: type = "choice"; break;
            case Editor::Bus: type = "bus"; break;
            case Editor::AuxBus: type = "aux-bus"; break;
        }
        std::cout << " [" << type << "; " << (p.value ? "stored" : "default");
        if (spec.range) std::cout << "; range=" << spec.range->min << ".." << spec.range->max;
        if (p.fallback) std::cout << "; default=" << *p.fallback;
        if (p.nth) std::cout << "; index=" << p.nth;
        if (spec.editor == Editor::Flag) std::cout << "; false=0,true=" << spec.flag_on;
        for (const auto& choice : spec.choices) std::cout << "; " << choice.value << "=" << choice.name;
        std::cout << "]";
    } else if (verbose) std::cout << " [unknown; read-only]";
    std::cout << '\n';
}

}  // namespace

int properties(wq::Workspace& workspace, const Options& options) {
    if (!options.id || (!options.list && options.property_edits.empty() && options.gets.empty())) return usage();
    const auto object = [&]() -> const wwiser::Object& {
        const auto* found = workspace.hierarchy().object(*options.id);
        if (!found) throw wwiser::Error("object not loaded");
        return *found;
    };
    if (options.command == "rtpc" || options.command == "state") {
        if (!options.list) return usage();
        if (options.command == "rtpc") {
            for (const auto& r : read_rtpcs(NodeView(wwiser::find_object(object(), "InitialRTPC")))) {
                std::cout << r.index << " " << r.param << " source=" << r.control_id << " " << r.accumulation_name << '\n';
                for (const auto& p : r.curve.points) std::cout << "  " << p.x << ":" << p.y << '\n';
            }
        } else {
            for (const auto& g : read_state_chunk(NodeView(wwiser::find_object(object(), "StateChunk"))).groups) {
                std::cout << "group " << g.group_id << '\n';
                for (const auto& s : g.states) {
                    std::cout << "  state " << s.state_id << '\n';
                    const auto values = state_values(s, workspace.hierarchy());
                    if (values) for (const auto& v : *values) std::cout << "    " << v.param << "=" << v.value << '\n';
                }
            }
        }
        return 0;
    }
    if (!options.property_edits.empty() && options.output.empty() && !options.dry_run) return usage();
    for (const auto& [operation, setting] : options.property_edits) {
        if (operation == "--reset" || operation == "--remove") {
            const auto params = resolve_param(object(), setting);
            if (params.size() != 1 || !params.front().info) throw wwiser::Error("unknown or ambiguous property");
            const auto& p = params.front();
            if (!p.property || !value_bundle(object())) throw wwiser::Error("not an optional bundle property");
            if (!p.value) throw wwiser::Error("property is not stored");
            if (operation == "--remove") {
                workspace.remove_property(object(), setting);
                std::cout << setting << " removed\n";
            } else {
                if (!p.fallback) throw wwiser::Error("no known default");
                const auto value = wq::property_value(*p.info, *p.fallback);
                workspace.set_field(p.value, value);
                std::cout << setting << "=" << wwiser::python_str(value) << " (reset)\n";
            }
            continue;
        }
        const auto eq = setting.find('=');
        if (eq == std::string::npos) throw wwiser::Error("expected Name=Value");
        const auto name = setting.substr(0, eq);
        const auto params = resolve_param(object(), name);
        if (params.size() != 1 || !params.front().info) throw wwiser::Error("unknown or ambiguous property");
        const auto& p = params.front();
        if (operation == "--add" && p.value) throw wwiser::Error("property already stored");
        const auto value = property_value(p, std::string_view(setting).substr(eq + 1));
        const auto editor = p.info->edit.editor;
        if (editor == Editor::Bus || editor == Editor::AuxBus) {
            const auto id = std::get<std::int64_t>(value);
            if (id) {
                const auto* bus = workspace.hierarchy().object(id, object());
                if (!bus || !wwiser::Hierarchy::is_bus(*bus) ||
                    (editor == Editor::AuxBus && bus->name() != "CAkAuxBus"))
                    throw wwiser::Error("target bus not loaded or wrong type; load Init.bnk too");
                if (wwiser::Hierarchy::is_bus(object())) {
                    std::unordered_set<const wwiser::Object*> seen{&object()};
                    for (const auto* node = bus; node && wwiser::Hierarchy::is_bus(*node);
                         node = workspace.hierarchy().parent(*node)) {
                        if (!seen.insert(node).second) throw wwiser::Error("routing cycle");
                    }
                }
            }
        }
        if (p.value) workspace.set_field(p.value, value);
        else if (p.property && value_bundle(object()) && property_id(object(), p.info->name))
            workspace.add_property(object(), name, value);
        else throw wwiser::Error("property cannot be added");
        std::cout << name << "=" << wwiser::python_str(value) << '\n';
    }
    for (const auto& name : options.gets) {
        const auto params = resolve_param(object(), name);
        if (params.empty()) throw wwiser::Error("unknown property");
        for (const auto& p : params) print_param(p, options.verbose);
    }
    if (options.list) for (const auto& p : object_params(object())) print_param(p, options.verbose);
    return options.property_edits.empty() || options.dry_run ? 0 : save_changes(workspace, options);
}

}  // namespace wq::cli
