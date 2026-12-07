#pragma once

#include "project/xml.h"

namespace wq::project {

// Emit the version 119 representations of an object and its nested objects.
void write_2023_object(XmlElement& object, std::string_view work_unit_id);

}  // namespace wq::project
