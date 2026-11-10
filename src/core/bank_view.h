#pragma once

#include <wwiser/format.h>
#include <wwiser/node.h>
#include <wwiser/value.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Read-only access to a parsed bank object by the names of its direct
// children, so the code reads "NodeBaseParams/AuxParams/byBitVector"
// without walking the tree by hand (project export, RTPC curves). Missing nodes give empty views and
// nullopt values: older bank versions lack some fields.

namespace wq {

// A field and the value it should have.
struct FieldEdit {
    const wwiser::Field* field = nullptr;
    wwiser::FieldValue value;
};

class NodeView {
public:
    NodeView() = default;
    explicit NodeView(const wwiser::Node* node) noexcept : node_(node) {}

    explicit operator bool() const noexcept { return node_ != nullptr; }
    const wwiser::Node* node() const noexcept { return node_; }

    NodeView object(std::string_view name) const;
    NodeView list(std::string_view name) const;
    // Items of a list (or the objects of a node).
    std::vector<NodeView> items() const;

    // The `nth` direct field with that name (some objects have two "byBitVector").
    const wwiser::Field* field(std::string_view name, int nth = 0) const;
    std::optional<std::int64_t> integer(std::string_view name, int nth = 0) const;
    std::optional<double> number(std::string_view name, int nth = 0) const;
    std::int64_t integer_or(std::string_view name, std::int64_t fallback, int nth = 0) const;
    double number_or(std::string_view name, double fallback, int nth = 0) const;
    // (value >> shift) & mask of an integer field, 0 if it is missing.
    std::int64_t bits(std::string_view name, unsigned shift, std::int64_t mask = 1, int nth = 0) const;
    bool flag(std::string_view name, unsigned bit, int nth = 0) const { return bits(name, bit, 1, nth) != 0; }
    // Every direct field with that name, e.g. all "ulChildID".
    std::vector<std::int64_t> integers(std::string_view name) const;

private:
    const wwiser::Node* child(wwiser::NodeKind kind, std::string_view name) const;

    const wwiser::Node* node_ = nullptr;
};

// The values of a HIRC object: its first object, "CAkSound" -> its
// "SoundInitialValues". Empty if it has none.
NodeView initial_values(const wwiser::Object& object);

// A value of an AkPropBundle with its name in the bank's AkPropID table.
struct BankProp {
    std::string name;
    double value = 0;
    std::uint32_t bits = 0;  // the union as stored: an id or an int of a prop the parser read as a float
};

// Values of "AkPropBundle<AkPropValue,unsigned char>" below `params`.
std::vector<BankProp> bank_props(const NodeView& params);

// A randomizer range of "AkPropBundle<RANGED_MODIFIERS<AkPropValue>>".
struct BankRange {
    std::string name;
    double min = 0;
    double max = 0;
    std::uint32_t min_bits = 0;  // as BankProp::bits
    std::uint32_t max_bits = 0;
};

// The 32 bits of an AkPropValue union as the bank stores them. The parser
// reads the union as an int or a float by its value, so an int prop with a
// negative or big value (an id) comes as a float.
std::uint32_t union_bits(const wwiser::Field* field);

// An int prop (DelayTime, TransitionTime in ms...) whatever way it was read.
inline std::int32_t union_int(std::uint32_t bits) noexcept { return static_cast<std::int32_t>(bits); }

std::vector<BankRange> bank_ranges(const NodeView& params);

// Number stored in a field, int or float.
std::optional<double> field_number(const wwiser::Field& field);

// Name of `id` in the table the parser gave `field` (modulators and objects
// use different tables for the same field), else in `fallback`; "0x.." if none.
std::string lut_name(const wwiser::Field* field, std::int64_t id, const wwiser::LutFormatter& fallback);

}  // namespace wq
