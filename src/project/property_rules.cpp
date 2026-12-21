#include "project/property_rules.h"

#include <charconv>
#include <cmath>
#include <format>

namespace wq::project {
namespace {

bool is_filter(std::string_view project_name) {
    return project_name.find("pass") != std::string_view::npos || project_name.find("LPF") != std::string_view::npos ||
           project_name.find("HPF") != std::string_view::npos;
}

}  // namespace

const PropertyInfo* exported_property(std::string_view bank_name) {
    const PropertyInfo* info = property_info(bank_name);
    return info && info->exported == PropExport::Property ? info : nullptr;
}

std::optional<ParameterProperty> parameter_property(std::string_view param) {
    if (const PropertyInfo* info = property_info(param); info && info->exported != PropExport::None) {
        const ProjectProperty& project = info->project;
        const bool filter = info->exported == PropExport::Property && is_filter(project.name);
        return ParameterProperty{std::string(project.name), project.type, project.linked, filter};
    }
    if (param.starts_with("BypassFX")) {
        const auto suffix = param.substr(std::string_view("BypassFX").size());
        std::size_t slot = 0;
        const auto [end, error] = std::from_chars(suffix.data(), suffix.data() + suffix.size(), slot);
        if (error == std::errc{} && end == suffix.data() + suffix.size() && slot < 255) {
            return ParameterProperty{std::format("BypassEffect{}", slot), PropType::Bool, false, false};
        }
    }
    if (const PropertyInfo* modulator = modulator_parameter_info(param)) {
        return ParameterProperty{std::string(modulator->project.name), modulator->project.type, false, false};
    }
    return std::nullopt;
}

std::optional<ParameterProperty> panner_parameter(std::int64_t, std::string_view param) {
    param = older_property_name(param);
    if (param == "Position_PAN_X_2D") {
        return ParameterProperty{"PanX", PropType::Real64, false, false};
    }
    if (param == "Position_PAN_Y_2D") {
        return ParameterProperty{"PanY", PropType::Real64, false, false};
    }
    return std::nullopt;
}

PropValue typed_value(PropType type, double value) {
    switch (type) {
        case PropType::Bool: return value != 0;
        case PropType::Int16:
        case PropType::Int32:
        case PropType::Uint32: return static_cast<std::int64_t>(std::lround(value));
        case PropType::Int64: return std::llround(value);
        case PropType::Real32:
        case PropType::Real64: return value;
        case PropType::String: break;  // no string comes from a number
    }
    return value;
}

std::optional<ModulatorProperty> modulator_property(std::string_view bank_name) {
    const PropertyInfo* info = modulator_property_info(bank_name);
    if (!info || info->exported != PropExport::Property) {
        return std::nullopt;
    }
    return ModulatorProperty{std::string(info->project.name), info->project.type, info->audio_default};
}

}  // namespace wq::project
