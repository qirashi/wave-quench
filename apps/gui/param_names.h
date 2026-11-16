#pragma once

#include "core/object_params.h"

#include <QString>

#include <string_view>

// Readable names of the settings of an object: AkPropBundle properties
// ("Volume") and fields ("bKillNewest") by core/property_table.h, and the
// titles of their groups.

namespace wq::gui {

// The name in the interface language; the bank's name if it has none.
QString param_label(std::string_view name);

QString group_title(wq::ParamGroup group);

}  // namespace wq::gui
