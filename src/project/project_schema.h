#pragma once

#include "project/project_export.h"
#include "project/xml.h"

namespace wq::project {

// Adapt an exported object tree (and its nested objects) to the target Wwise schema.
void adapt_object_schema(XmlElement& object, std::string_view work_unit_id, ProjectVersion version);

}  // namespace wq::project
