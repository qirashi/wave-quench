#include "core/prop_edit.h"

#include "core/edit_tools.h"
#include "core/object_params.h"

#include <wwiser/bank_edit.h>
#include <wwiser/defs.h>
#include <wwiser/errors.h>
#include <wwiser/format.h>
#include <wwiser/finder.h>

#include <cmath>
#include <format>

namespace wq {

wwiser::FieldValue property_value(const PropertyInfo& info, double value) {
    if (info.stored_as_integer()) {
        return static_cast<std::int64_t>(std::llround(value));
    }
    return value;
}

std::optional<std::int64_t> property_id(const wwiser::Object& object, std::string_view name) {
    const auto& defs = object.root().defs();
    const auto& table = has_modulator_params(object) ? defs.modulator_prop_id() : defs.prop_id();
    for (const auto& entry : table.entries()) {
        if (entry.text == name) {
            return entry.key;
        }
    }
    const auto canonical = older_property_name(name);
    std::optional<std::int64_t> found;
    for (const auto& entry : table.entries()) {
        if (older_property_name(entry.text) == canonical) {
            if (found) {
                return std::nullopt;  // ambiguous alias
            }
            found = entry.key;
        }
    }
    return found;
}

namespace {

// `set` called with the bundle `bundle_of` gives and the id of the property
// in a copy of the bank, which is parsed again after it.
template <typename BundleOf, typename Set>
std::unique_ptr<wwiser::Root> with_bundle_edit(const wwiser::Root& bank, std::int64_t id, std::string_view name,
                                               BundleOf bundle_of, Set set) {
    auto work = wwiser::rebuild(bank);
    const wwiser::Object* object = wwiser::find_hirc_object(*work, id);
    if (!object) {
        throw wwiser::Error(std::format("{} has no object {}", bank.filename(), id));
    }
    const wwiser::Object* bundle = bundle_of(*object);
    if (!bundle) {
        throw wwiser::Error(std::format("{} keeps no property bundle", id));
    }
    const auto prop = property_id(*object, name);
    if (!prop) {
        throw wwiser::Error(std::format("{} (v{}) has no property {}", bank.filename(), bank.version(), name));
    }
    // Tree nodes are never const objects (wwiser/finder.h).
    set(const_cast<wwiser::Object&>(*bundle), *prop);
    auto result = wwiser::rebuild(*work);
    check_parsed(bank, *result);
    return result;
}

}  // namespace

std::unique_ptr<wwiser::Root> with_property(const wwiser::Root& bank, std::int64_t id, std::string_view name,
                                            const wwiser::FieldValue& value) {
    return with_bundle_edit(bank, id, name, value_bundle, [&value](wwiser::Object& bundle, std::int64_t prop) {
        wwiser::set_prop(bundle, prop, value);
    });
}

std::unique_ptr<wwiser::Root> without_property(const wwiser::Root& bank, std::int64_t id, std::string_view name) {
    return with_bundle_edit(bank, id, name, value_bundle, [](wwiser::Object& bundle, std::int64_t prop) {
        for (auto* child : bundle.children()) {
            if (child->kind() != wwiser::NodeKind::List || child->name() != "pProps") continue;
            for (auto* item : child->children()) {
                const auto* field = wwiser::find_field(*item, "pID");
                if (field && field->int_value() == prop) {
                    bundle.root().remove_node(*item);
                    return;
                }
            }
        }
        throw wwiser::Error("property is not stored");
    });
}

std::unique_ptr<wwiser::Root> with_property_range(const wwiser::Root& bank, std::int64_t id, std::string_view name,
                                                  const wwiser::FieldValue& min, const wwiser::FieldValue& max) {
    return with_bundle_edit(bank, id, name, range_bundle, [&](wwiser::Object& bundle, std::int64_t prop) {
        wwiser::set_prop_range(bundle, prop, min, max);
    });
}

}  // namespace wq
