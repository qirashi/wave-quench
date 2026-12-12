#include "core/music_sync.h"

#include <algorithm>
#include <cmath>
#include <ranges>

namespace wq {
namespace {

constexpr double kEpsilonMs = 1e-6;

using i18n::Text;

constexpr Choice kSyncTypes[] = {
    {0, "Immediate", Text::ChoiceSyncImmediate},  {1, "Next Grid", Text::ChoiceSyncNextGrid},
    {2, "Next Bar", Text::ChoiceSyncNextBar},     {3, "Next Beat", Text::ChoiceSyncNextBeat},
    {4, "Next Cue", Text::ChoiceSyncNextCue},     {5, "Next Custom Cue", Text::ChoiceSyncNextCustomCue},
    {6, "Entry Cue", Text::ChoiceSyncEntryCue},   {7, "Exit Cue", Text::ChoiceSyncExitCue},
    {8, "Exit Never", Text::ChoiceSyncExitNever}, {9, "Last Exit Position", Text::ChoiceSyncLastExitPosition},
};

constexpr Choice kEntryTypes[] = {
    {0, "Entry Cue", Text::ChoiceSyncEntryCue},
    {1, "Same Time as Playing Segment", Text::ChoiceEntrySameTime},
    {2, "Random Cue", Text::ChoiceEntryRandomCue},
    {3, "Random Custom Cue", Text::ChoiceEntryRandomCustomCue},
    {4, "Last Exit Time", Text::ChoiceEntryLastExitTime},
};
constexpr double kDefaultTempo = 120;

double beat_ms(const MusicMeter& meter) {
    const double quarter = 60000.0 / (meter.tempo > 0 ? meter.tempo : kDefaultTempo);
    if ((meter.bank_version == 135 || meter.bank_version == 150) && meter.beat_value > 0) {
        return quarter * 4 / static_cast<double>(meter.beat_value);
    }
    return quarter;
}

double bar_ms(const MusicMeter& meter) {
    return beat_ms(meter) * static_cast<double>(std::max<std::int64_t>(meter.beats_per_bar, 1));
}

// The first point of origin + k * period (k >= 0) at `from` or later, up to `limit`.
std::optional<double> grid_point(double origin, double period, double from, double limit) {
    if (period <= 0) {
        return std::nullopt;
    }
    const double steps = std::max(std::ceil((from - origin) / period - kEpsilonMs), 0.0);
    const double point = origin + steps * period;
    return point <= limit + kEpsilonMs ? std::optional(point) : std::nullopt;
}

bool matches(const MusicCue& cue, std::int64_t cue_filter) {
    return is_custom_cue(cue) && (cue_filter == 0 || cue.id == cue_filter);
}

// The first of the positions at `from` or later, up to `limit`.
std::optional<double> first_from(const std::vector<double>& positions, double from, double limit) {
    std::optional<double> first;
    for (const double position : positions) {
        if (position >= from - kEpsilonMs && position <= limit + kEpsilonMs && (!first || position < *first)) {
            first = position;
        }
    }
    return first;
}

std::vector<double> cue_positions(const MusicSegmentInfo& segment, bool custom_only, std::int64_t cue_filter) {
    std::vector<double> positions;
    if (!custom_only) {
        positions = {entry_cue_ms(segment), exit_cue_ms(segment)};
    }
    for (const MusicCue& cue : segment.cues) {
        if (custom_only ? matches(cue, cue_filter) : is_custom_cue(cue)) {
            positions.push_back(cue.position_ms);
        }
    }
    return positions;
}

// The rule names the object by one of its ids, or anything by -1.
bool names(std::span<const std::int64_t> rule_ids, std::span<const std::int64_t> ids) {
    return std::ranges::any_of(rule_ids,
                               [&](std::int64_t id) { return id == -1 || std::ranges::find(ids, id) != ids.end(); });
}

}  // namespace

const ValueSpec& sync_type_spec() {
    static const ValueSpec spec{Editor::Choice, std::nullopt, kSyncTypes};
    return spec;
}

const ValueSpec& entry_type_spec() {
    static const ValueSpec spec{Editor::Choice, std::nullopt, kEntryTypes};
    return spec;
}

bool is_custom_cue(const MusicCue& cue) {
    return cue.id != std::int64_t{entry_cue_id()} && cue.id != std::int64_t{exit_cue_id()};
}

std::optional<double> next_sync_ms(const MusicSegmentInfo& segment, const MusicMeter& meter, std::int64_t sync_type,
                                   std::int64_t cue_filter, double from_ms) {
    const double entry = entry_cue_ms(segment);
    const double exit = exit_cue_ms(segment);
    const double from = std::max(from_ms, 0.0);
    if (from > exit + kEpsilonMs) {
        return std::nullopt;
    }
    switch (static_cast<MusicSync>(sync_type)) {
        case MusicSync::Immediate: return from;
        case MusicSync::NextGrid: {
            const double period = meter.grid_period_ms > 0 ? meter.grid_period_ms : bar_ms(meter);
            return grid_point(entry + meter.grid_offset_ms, period, from, exit);
        }
        case MusicSync::NextBar: return grid_point(entry, bar_ms(meter), from, exit);
        case MusicSync::NextBeat: return grid_point(entry, beat_ms(meter), from, exit);
        case MusicSync::NextCue: return first_from(cue_positions(segment, false, 0), from, exit);
        case MusicSync::NextCustomCue: return first_from(cue_positions(segment, true, cue_filter), from, exit);
        case MusicSync::EntryCue: return entry >= from - kEpsilonMs ? std::optional(entry) : std::nullopt;
        case MusicSync::ExitNever: return std::nullopt;
        case MusicSync::ExitCue:
        case MusicSync::LastExitPosition: break;
    }
    return exit;
}

std::vector<double> entry_cues_ms(const MusicSegmentInfo& segment, std::int64_t entry_type, std::int64_t cue_filter) {
    const double entry = entry_cue_ms(segment);
    switch (static_cast<MusicEntry>(entry_type)) {
        case MusicEntry::RandomCue: {
            std::vector<double> cues{entry};
            const auto custom = cue_positions(segment, true, 0);
            cues.insert(cues.end(), custom.begin(), custom.end());
            return cues;
        }
        case MusicEntry::RandomCustomCue: {
            auto cues = cue_positions(segment, true, cue_filter);
            return cues.empty() ? std::vector<double>{entry} : cues;
        }
        case MusicEntry::EntryCue:
        case MusicEntry::SameTime:
        case MusicEntry::LastExitTime: break;
    }
    return {entry};
}

const TransitionRule* find_transition_rule(std::span<const TransitionRule> rules, std::span<const std::int64_t> from,
                                           std::span<const std::int64_t> to) {
    for (const TransitionRule& rule : std::views::reverse(rules)) {
        if (names(rule.sources, from) && names(rule.destinations, to)) {
            return &rule;
        }
    }
    return nullptr;
}

TransitionRule default_transition_rule() {
    TransitionRule rule;
    rule.sources = {-1};
    rule.destinations = {-1};
    rule.sync_type = static_cast<std::int64_t>(MusicSync::ExitCue);
    rule.play_post_exit = true;
    rule.play_pre_entry = true;
    return rule;
}

}  // namespace wq
