#include "param_names.h"

#include "gui_text.h"

namespace wq::gui {

QString param_label(std::string_view name) {
    const wq::PropertyInfo* info = wq::property_info(name);
    if (!info) {
        info = wq::modulator_property_info(name);
    }
    if (!info) {
        info = wq::modulator_parameter_info(name);  // an RTPC on a modulator
    }
    if (info && info->label) {
        return tx(*info->label);
    }
    return QString::fromUtf8(name.data(), static_cast<qsizetype>(name.size()));
}

QString group_title(wq::ParamGroup group) {
    switch (group) {
        case wq::ParamGroup::Main: return tx(Text::ParamsGroupMain);
        case wq::ParamGroup::Conversion: return tx(Text::ParamsGroupConversion);
        case wq::ParamGroup::Streaming: return tx(Text::ParamsGroupStreaming);
        case wq::ParamGroup::Optimization: return tx(Text::ParamsGroupOptimization);
        case wq::ParamGroup::Routing: return tx(Text::ParamsGroupRouting);
        case wq::ParamGroup::Positioning: return tx(Text::ParamsGroupPositioning);
        case wq::ParamGroup::Midi: return tx(Text::ParamsGroupMidi);
        case wq::ParamGroup::Other: return tx(Text::ParamsGroupOther);
    }
    return {};
}

}  // namespace wq::gui
