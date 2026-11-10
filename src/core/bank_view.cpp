#include "core/bank_view.h"

#include <wwiser/format.h>
#include <wwiser/value.h>

#include <bit>
#include <format>
#include <variant>

namespace wq {

const wwiser::Node* NodeView::child(wwiser::NodeKind kind, std::string_view name) const {
    if (!node_) {
        return nullptr;
    }
    for (const auto& item : node_->children()) {
        if (item->kind() == kind && item->name() == name) {
            return item.get();
        }
    }
    return nullptr;
}

NodeView NodeView::object(std::string_view name) const {
    return NodeView(child(wwiser::NodeKind::Object, name));
}

NodeView NodeView::list(std::string_view name) const {
    return NodeView(child(wwiser::NodeKind::List, name));
}

NodeView initial_values(const wwiser::Object& object) {
    for (const auto& item : object.children()) {
        if (item->kind() == wwiser::NodeKind::Object) {
            return NodeView(item.get());
        }
    }
    return {};
}

std::vector<NodeView> NodeView::items() const {
    std::vector<NodeView> result;
    if (!node_) {
        return result;
    }
    for (const auto& item : node_->children()) {
        if (item->kind() == wwiser::NodeKind::Object) {
            result.emplace_back(item.get());
        }
    }
    return result;
}

const wwiser::Field* NodeView::field(std::string_view name, int nth) const {
    if (!node_) {
        return nullptr;
    }
    for (const auto& item : node_->children()) {
        if (item->kind() == wwiser::NodeKind::Field && item->name() == name && nth-- == 0) {
            return static_cast<const wwiser::Field*>(item.get());
        }
    }
    return nullptr;
}

std::optional<std::int64_t> NodeView::integer(std::string_view name, int nth) const {
    const wwiser::Field* found = field(name, nth);
    return found ? wwiser::as_int(found->value()) : std::nullopt;
}

std::optional<double> NodeView::number(std::string_view name, int nth) const {
    const wwiser::Field* found = field(name, nth);
    return found ? field_number(*found) : std::nullopt;
}

std::int64_t NodeView::integer_or(std::string_view name, std::int64_t fallback, int nth) const {
    return integer(name, nth).value_or(fallback);
}

double NodeView::number_or(std::string_view name, double fallback, int nth) const {
    return number(name, nth).value_or(fallback);
}

std::int64_t NodeView::bits(std::string_view name, unsigned shift, std::int64_t mask, int nth) const {
    return (integer_or(name, 0, nth) >> shift) & mask;
}

std::vector<std::int64_t> NodeView::integers(std::string_view name) const {
    std::vector<std::int64_t> result;
    if (!node_) {
        return result;
    }
    for (const auto& item : node_->children()) {
        if (item->kind() == wwiser::NodeKind::Field && item->name() == name) {
            if (const auto value = wwiser::as_int(static_cast<const wwiser::Field&>(*item).value())) {
                result.push_back(*value);
            }
        }
    }
    return result;
}

std::optional<double> field_number(const wwiser::Field& field) {
    const wwiser::FieldValue& value = field.value();
    if (const auto* real = std::get_if<double>(&value)) {
        return *real;
    }
    if (const auto* signed_value = std::get_if<std::int64_t>(&value)) {
        return static_cast<double>(*signed_value);
    }
    if (const auto* unsigned_value = std::get_if<std::uint64_t>(&value)) {
        return static_cast<double>(*unsigned_value);
    }
    return std::nullopt;
}

std::string lut_name(const wwiser::Field* field, std::int64_t id, const wwiser::LutFormatter& fallback) {
    const auto* table = field ? dynamic_cast<const wwiser::LutFormatter*>(field->formatter()) : nullptr;
    const auto name = (table ? *table : fallback).find(id);
    return name ? std::string(*name) : std::format("0x{:X}", id);
}

namespace {

// The table of the pID field: AkPropID, or the modulator properties.
std::string prop_name(const NodeView& item, std::int64_t id) {
    return lut_name(item.field("pID"), id, item.node()->root().defs().prop_id());
}

}  // namespace

std::vector<BankProp> bank_props(const NodeView& params) {
    std::vector<BankProp> props;
    const NodeView bundle = params.object("AkPropBundle<AkPropValue,unsigned char>");
    if (!bundle) {
        return props;
    }
    for (const NodeView& item : bundle.list("pProps").items()) {
        const auto id = item.integer("pID");
        const auto value = item.number("pValue");
        if (!id || !value) {
            continue;
        }
        props.push_back({prop_name(item, *id), *value, union_bits(item.field("pValue"))});
    }
    return props;
}

std::uint32_t union_bits(const wwiser::Field* field) {
    if (!field) {
        return 0;
    }
    const wwiser::FieldValue& value = field->value();
    if (const auto* real = std::get_if<double>(&value)) {
        return std::bit_cast<std::uint32_t>(static_cast<float>(*real));
    }
    if (const auto* signed_value = std::get_if<std::int64_t>(&value)) {
        return static_cast<std::uint32_t>(*signed_value);
    }
    if (const auto* unsigned_value = std::get_if<std::uint64_t>(&value)) {
        return static_cast<std::uint32_t>(*unsigned_value);
    }
    return 0;
}

std::vector<BankRange> bank_ranges(const NodeView& params) {
    std::vector<BankRange> ranges;
    const NodeView bundle = params.object("AkPropBundle<RANGED_MODIFIERS<AkPropValue>>");
    if (!bundle) {
        return ranges;
    }
    for (const NodeView& item : bundle.list("pProps").items()) {
        const auto id = item.integer("pID");
        if (!id) {
            continue;
        }
        ranges.push_back({prop_name(item, *id), item.number_or("min", 0), item.number_or("max", 0),
                          union_bits(item.field("min")), union_bits(item.field("max"))});
    }
    return ranges;
}

}  // namespace wq
