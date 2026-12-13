#include "commands.h"
#include "common.h"
#include "core/object_params.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include <charconv>
#include <cmath>
#include <iostream>

namespace wq::cli {

int properties(wq::Workspace& workspace, const Options& options) {
    if (!options.id || (!options.list && options.settings.empty())) return usage();
    const auto object = [&]() -> const wwiser::Object& {
        const auto* found = workspace.hierarchy().object(*options.id);
        if (!found) throw wwiser::Error("object not loaded");
        return *found;
    };
    if (options.command == "rtpc" || options.command == "state") {
        if (!options.settings.empty()) throw wwiser::Error("structural sync editing is not supported yet");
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
    if (!options.settings.empty() && options.output.empty() && !options.dry_run) return usage();
    for (const auto& setting : options.settings) {
        const auto eq = setting.find('=');
        if (eq == std::string::npos) throw wwiser::Error("expected Name=Value");
        const auto name = setting.substr(0, eq);
        double value = 0;
        const auto end = setting.data() + setting.size();
        const auto parsed = std::from_chars(setting.data() + eq + 1, end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value))
            throw wwiser::Error("invalid numeric value");
        const auto params = object_params(object(), name);
        if (params.size() != 1 || !params.front().info) throw wwiser::Error("unknown or ambiguous property");
        const auto& p = params.front();
        if (p.info->edit.editor != Editor::Number) throw wwiser::Error("only numeric properties supported");
        if (p.info->edit.range && !p.info->edit.range->contains(value)) throw wwiser::Error("value outside range");
        if (p.value) workspace.set_field(p.value, value);
        else if (p.property && p.fallback) workspace.add_property(object(), name, value);
        else throw wwiser::Error("property cannot be added");
        std::cout << name << "=" << value << '\n';
    }
    if (options.list) for (const auto& p : object_params(object())) {
        std::cout << p.name << "=";
        if (p.value) std::cout << wwiser::python_str(p.value.value());
        else if (p.fallback) std::cout << *p.fallback << " (default)";
        std::cout << '\n';
    }
    return options.settings.empty() || options.dry_run ? 0 : save_changes(workspace, options);
}

}  // namespace wq::cli
