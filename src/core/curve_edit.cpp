#include "core/curve_edit.h"

#include "core/bank_view.h"
#include "core/edit_tools.h"
#include "core/rtpc.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/hierarchy.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <format>
#include <optional>
#include <utility>
#include <vector>

namespace wq {
namespace {

using wwiser::FieldType;

constexpr double kFullVolume = 1;  // crossfade curves keep 0..1
constexpr double kNoPointsTo = 100;

void append(std::vector<std::uint8_t>& bytes, const std::vector<std::uint8_t>& more) {
    bytes.insert(bytes.end(), more.begin(), more.end());
}

// An AkRTPCGraphPoint: From, To, Interp.
std::vector<std::uint8_t> point_bytes(const wwiser::Root& bank, double x, double y, CurveShape shape) {
    auto bytes = wwiser::encode_field(bank, FieldType::F32, x);
    append(bytes, wwiser::encode_field(bank, FieldType::F32, y));
    append(bytes, wwiser::encode_field(bank, FieldType::U32, static_cast<std::int64_t>(shape)));
    return bytes;
}

// The list of points counted by the field at `count` in `bank`.
wwiser::List& counted_list(const wwiser::Root& bank, const FieldPath& count) {
    const auto field = field_at(bank, count);
    if (!field || !field.field().parent()) {
        throw wwiser::Error(std::format("{} has no such curve", bank.filename()));
    }
    for (wwiser::Node* child : field.field().parent()->children()) {
        if (child->kind() == wwiser::NodeKind::List &&
            static_cast<const wwiser::List*>(child)->count_field() == &field.field()) {
            return static_cast<wwiser::List&>(*child);
        }
    }
    throw wwiser::Error(std::format("{}: {} counts no list", bank.filename(), field.field().name()));
}

const wwiser::Object& container_in(wwiser::Root& bank, std::int64_t id) {
    const wwiser::Object* object = wwiser::find_hirc_object(bank, id);
    if (!object) {
        throw wwiser::Error(std::format("{} has no object {}", bank.filename(), id));
    }
    return *object;
}

// The list of children of track `track` of a blend container.
wwiser::List& track_children(const wwiser::Object& container, std::size_t track) {
    const auto layers = initial_values(container).list("pLayers").items();
    if (track >= layers.size()) {
        throw wwiser::Error(std::format("{} has no track {}", wwiser::Hierarchy::id(container).value_or(0), track + 1));
    }
    const NodeView assocs = layers[track].object("LayerInitialValues").list("assocs");
    if (!assocs) {
        throw wwiser::Error("the track keeps no children");
    }
    // Tree nodes are never const objects (wwiser/finder.h).
    return const_cast<wwiser::List&>(static_cast<const wwiser::List&>(*assocs.node()));
}

wwiser::Object* child_in(wwiser::List& assocs, std::int64_t child) {
    for (wwiser::Object* assoc : list_items(assocs)) {
        if (NodeView(assoc).integer_or("ulAssociatedChildID", 0) == child) {
            return assoc;
        }
    }
    return nullptr;
}

// From the first X to the last of the curves of the other children.
std::pair<double, double> track_x_range(wwiser::List& assocs) {
    std::optional<std::pair<double, double>> range;
    for (wwiser::Object* assoc : list_items(assocs)) {
        const auto points = read_curve(NodeView(assoc)).points;
        if (points.empty()) {
            continue;
        }
        const double from = points.front().x;
        const double to = points.back().x;
        range = range ? std::pair(std::min(range->first, from), std::max(range->second, to)) : std::pair(from, to);
    }
    return range.value_or(std::pair(0.0, kNoPointsTo));
}

std::unique_ptr<wwiser::Root> parsed_again(const wwiser::Root& bank, const wwiser::Root& work) {
    auto result = wwiser::rebuild(work);
    check_parsed(bank, *result);
    return result;
}

}  // namespace

std::unique_ptr<wwiser::Root> with_curve_point(const wwiser::Root& bank, const FieldPath& count, std::size_t index,
                                               double x, double stored_y) {
    auto work = wwiser::rebuild(bank);
    wwiser::List& list = counted_list(*work, count);
    const auto points = list_items(list);
    index = std::min(index, points.size());
    const auto shape =
        index > 0 ? static_cast<CurveShape>(NodeView(points[index - 1]).integer_or("Interp", 4)) : CurveShape::Linear;
    wwiser::insert_item(list, index, point_bytes(*work, x, stored_y, shape));
    return parsed_again(bank, *work);
}

std::unique_ptr<wwiser::Root> without_curve_point(const wwiser::Root& bank, const FieldPath& count, std::size_t index) {
    auto work = wwiser::rebuild(bank);
    const auto points = list_items(counted_list(*work, count));
    if (index >= points.size()) {
        throw wwiser::Error(std::format("{}: the curve has no point {}", bank.filename(), index + 1));
    }
    wwiser::remove_item(*points[index]);
    return parsed_again(bank, *work);
}

std::optional<TrackChild> track_child(const wwiser::Root& bank, std::int64_t container, std::size_t track,
                                      std::int64_t child) {
    // Tree nodes are never const objects (wwiser/finder.h).
    const wwiser::Object* object = wwiser::find_hirc_object(const_cast<wwiser::Root&>(bank), container);
    if (!object || track >= initial_values(*object).list("pLayers").items().size()) {
        return std::nullopt;
    }
    const auto items = list_items(track_children(*object, track));
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (NodeView(items[i]).integer_or("ulAssociatedChildID", 0) == child) {
            return TrackChild{wwiser::node_bytes(*items[i]), i};
        }
    }
    return std::nullopt;
}

std::unique_ptr<wwiser::Root> with_track_child(const wwiser::Root& bank, std::int64_t container, std::size_t track,
                                               std::int64_t child, const TrackChild* earlier) {
    auto work = wwiser::rebuild(bank);
    const wwiser::Object& object = container_in(*work, container);
    const auto children = initial_values(object).object("Children").integers("ulChildID");
    if (std::ranges::find(children, child) == children.end()) {
        throw wwiser::Error(std::format("{} isn't a child of {}", child, container));
    }
    if (work->custom()) {
        throw wwiser::Error(std::format("{}: tracks of custom banks aren't edited", bank.filename()));
    }
    wwiser::List& assocs = track_children(object, track);
    if (child_in(assocs, child)) {
        throw wwiser::Error(std::format("track {} of {} plays {} already", track + 1, container, child));
    }
    if (earlier) {
        wwiser::insert_item(assocs, earlier->position, earlier->bytes);
        return parsed_again(bank, *work);
    }
    const auto [from, to] = track_x_range(assocs);
    auto bytes = wwiser::encode_field(*work, FieldType::Tid, child);
    append(bytes, wwiser::encode_field(*work, FieldType::U32, std::int64_t{2}));  // ulCurveSize
    append(bytes, point_bytes(*work, from, kFullVolume, CurveShape::Linear));
    append(bytes, point_bytes(*work, to, kFullVolume, CurveShape::Linear));
    wwiser::insert_item(assocs, list_items(assocs).size(), std::move(bytes));  // the tracks keep them unsorted
    return parsed_again(bank, *work);
}

std::unique_ptr<wwiser::Root> without_track_child(const wwiser::Root& bank, std::int64_t container, std::size_t track,
                                                  std::int64_t child) {
    auto work = wwiser::rebuild(bank);
    wwiser::Object* assoc = child_in(track_children(container_in(*work, container), track), child);
    if (!assoc) {
        throw wwiser::Error(std::format("track {} of {} doesn't play {}", track + 1, container, child));
    }
    wwiser::remove_item(*assoc);
    return parsed_again(bank, *work);
}

}  // namespace wq
