#include "core/changes.h"

#include <wwiser/finder.h>

namespace wq {

const std::vector<std::uint8_t>& SharedBytes::none() noexcept {
    static const std::vector<std::uint8_t> none;
    return none;
}

FieldAddress address_of(const wwiser::FieldRef& value) {
    return {wwiser::node_path(value.field()), value.part_index()};
}

wwiser::FieldRef value_at(const wwiser::Root& bank, const FieldAddress& address) {
    const wwiser::Node* node = wwiser::node_at(bank, address.path);
    if (!node || node->kind() != wwiser::NodeKind::Field) {
        return {};
    }
    const auto& field = static_cast<const wwiser::Field&>(*node);
    if (!address.part) {
        return field;
    }
    return *address.part < field.parts().size() ? wwiser::FieldRef(field, *address.part) : wwiser::FieldRef{};
}

bool is_error(IssueKind kind) noexcept {
    switch (kind) {
        case IssueKind::NotWem:
        case IssueKind::RemovedObjectReferenced:
        case IssueKind::RemovedMediaReferenced:
        case IssueKind::MediaEntryBroken:
        case IssueKind::SourceSizeMismatch:
        case IssueKind::SourceCodecMismatch:
        case IssueKind::StreamedSizeOutside:
        case IssueKind::PrefetchStartMismatch: return true;
        default: return false;
    }
}

std::vector<Issue> check_change(const Change& change, std::size_t index) {
    std::vector<Issue> issues;
    if (change.kind != ChangeKind::Media) {
        return issues;
    }
    const auto before = wwiser::read_wem_info(change.original);
    const auto after = wwiser::read_wem_info(change.replacement);
    const auto add = [&](IssueKind kind) { issues.push_back({kind, index, before, after}); };

    if (!after) {
        add(IssueKind::NotWem);
        return issues;
    }
    if (!before) {
        return issues;
    }
    if (before->format_tag != after->format_tag) {
        add(IssueKind::CodecChanged);
    }
    if (before->channels != after->channels) {
        add(IssueKind::ChannelsChanged);
    }
    if (before->sample_rate != after->sample_rate) {
        add(IssueKind::SampleRateChanged);
    }
    return issues;
}

}  // namespace wq
