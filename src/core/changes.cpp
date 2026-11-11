#include "core/changes.h"

namespace wq {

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
