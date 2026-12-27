#include "core/name_bases.h"

#include "core/media_names.h"
#include "core/strings.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>
#include <wwiser/value.h>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace wq {
namespace {

constexpr std::string_view kSpaces = " \t\r";
constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(kSpaces);
    if (first == std::string_view::npos) {
        return {};
    }
    return text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

bool hashable(std::string_view name) {
    const std::string lowname = lowercase(name);
    return wwiser::fnv::is_hashable(lowname) || wwiser::fnv::is_hashable_extended(lowname);
}

// "@tag value" or "@tag:language value". Returns false for unknown or invalid tags.
bool parse_tag(std::string_view line, LocalizedText& name, LocalizedText& title, std::optional<int>& version) {
    const auto space = line.find_first_of(kSpaces);
    const std::string_view key = line.substr(1, space == std::string_view::npos ? line.size() - 1 : space - 1);
    const std::string_view value = space == std::string_view::npos ? std::string_view{} : trim(line.substr(space));
    const auto colon = key.find(':');
    const std::string_view tag = key.substr(0, colon);
    const std::string_view language = colon == std::string_view::npos ? std::string_view{} : key.substr(colon + 1);
    if (tag == "name") {
        name.set(language, value);
        return true;
    }
    if (tag == "title") {
        title.set(language, value);
        return true;
    }
    if (tag == "version") {
        int parsed = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
        if (language.empty() && error == std::errc{} && end == value.data() + value.size() && parsed >= 1) {
            version = parsed;
            return true;
        }
    }
    return false;
}

// Other tags are skipped, so a base written for a newer version still loads.
void read_tag(std::string_view line, std::size_t number, NameBase& base) {
    if (!parse_tag(line, base.name, base.title, base.version)) {
        base.unknown_tag_lines.push_back(number);
    }
}

}  // namespace

void LocalizedText::set(std::string_view language, std::string_view text) {
    const auto same = std::ranges::find(values, language, &std::pair<std::string, std::string>::first);
    if (same != values.end()) {
        same->second = text;
    } else {
        values.emplace_back(language, text);
    }
}

std::string_view LocalizedText::in(std::string_view language) const {
    for (const std::string_view wanted : {language, std::string_view{}}) {
        const auto found = std::ranges::find(values, wanted, &std::pair<std::string, std::string>::first);
        if (found != values.end()) {
            return found->second;
        }
    }
    return values.empty() ? std::string_view{} : std::string_view(values.front().second);
}

std::string media_base_path(std::string_view path) {
    std::string result(trim(path));
    std::ranges::replace(result, '\\', '/');
    if (result.size() <= 4 || lowercase(std::string_view(result).substr(result.size() - 4)) != ".wav" ||
        result.find(':') != std::string::npos || std::ranges::any_of(result, [](unsigned char c) { return c < 32; })) {
        return {};
    }
    std::string_view rest(result);
    for (;;) {
        const auto slash = rest.find('/');
        const auto part = rest.substr(0, slash);
        if (part.empty() || part == "." || part == ".." || part.back() == ' ' || part.back() == '.') {
            return {};
        }
        if (slash == std::string_view::npos) {
            return part.size() > 4 ? result : std::string{};
        }
        rest.remove_prefix(slash + 1);
    }
}

NameBase read_name_base_stream(std::istream& in, const std::filesystem::path& file) {
    NameBase base;
    base.file = file;
    enum class Section { Ungrouped, States, Switches, Media };
    Section section = Section::Ungrouped;
    std::optional<std::size_t> current_group;
    std::unordered_set<std::string> seen;
    std::string line;
    for (std::size_t number = 1; std::getline(in, line); ++number) {
        std::string_view text = line;
        if (number == 1 && text.starts_with(kUtf8Bom)) {
            text.remove_prefix(kUtf8Bom.size());
        }
        const bool indented = !text.empty() && (text.front() == ' ' || text.front() == '\t');
        text = trim(text);
        // Comments and sections. [States] and [Switches] group indented values under the group above.
        if (text.empty() || text.starts_with('#')) {
            continue;
        }
        if (text.starts_with('[') && text.ends_with(']')) {
            const std::string name = lowercase(trim(text.substr(1, text.size() - 2)));
            if (name == "states") {
                section = Section::States;
            } else if (name == "switches") {
                section = Section::Switches;
            } else if (name == "media" && base.version.value_or(1) >= 2) {
                section = Section::Media;
            } else if (name == "ungrouped") {
                section = Section::Ungrouped;
            } else {
                base.unknown_section_lines.push_back(number);
                section = Section::Ungrouped;
            }
            current_group.reset();
            continue;
        }
        if (text.starts_with('@')) {
            read_tag(text, number, base);
            continue;
        }
        if (section == Section::Media) {
            const auto space = text.find_first_of(kSpaces);
            const auto key = text.substr(0, space);
            std::uint32_t id = 0;
            const auto [end, error] = std::from_chars(key.data(), key.data() + key.size(), id);
            auto path = space == text.npos ? std::string{} : media_base_path(text.substr(space));
            if (error != std::errc{} || end != key.data() + key.size() || !id || id == UINT32_MAX || path.empty()) {
                base.rejected_lines.push_back(number);
            } else {
                const auto [it, fresh] = base.media.try_emplace(id);
                if (fresh) {
                    it->second = std::move(path);
                } else if (lowercase(it->second) != lowercase(path)) {
                    base.rejected_lines.push_back(number);
                }
            }
            continue;
        }
        const std::string low = lowercase(text);
        if (section == Section::States || section == Section::Switches) {
            if (!wwiser::fnv::is_hashable(low) || (indented && !current_group)) {
                base.rejected_lines.push_back(number);
                continue;
            }
            auto& groups = section == Section::States ? base.state_groups : base.switch_groups;
            if (!indented) {
                const auto found = std::ranges::find_if(
                    groups, [&](const SyncGroupEntry& entry) { return lowercase(entry.group) == low; });
                if (found != groups.end()) {
                    current_group = static_cast<std::size_t>(found - groups.begin());
                } else {
                    current_group = groups.size();
                    groups.push_back({std::string(text), {}});
                }
            } else {
                auto& values = groups[*current_group].values;
                const bool exists = std::ranges::any_of(
                    values, [&](const std::string& existing) { return lowercase(existing) == low; });
                if (!exists) {
                    values.emplace_back(text);
                }
            }
        } else if (!hashable(text)) {
            base.rejected_lines.push_back(number);
            continue;
        }
        if (seen.insert(low).second) {
            base.names.emplace_back(text);
        }
    }
    if (base.name.values.empty()) {
        base.name.set({}, wwiser::path_to_utf8(file.stem()));
    }
    return base;
}

NameBaseHeader read_name_base_header(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("can't open the file");
    }
    NameBaseHeader header;
    header.file = file;
    std::string line;
    for (std::size_t number = 1; std::getline(in, line); ++number) {
        std::string_view text = line;
        if (number == 1 && text.starts_with(kUtf8Bom)) {
            text.remove_prefix(kUtf8Bom.size());
        }
        text = trim(text);
        if (text.empty() || text.starts_with('#')) {
            continue;
        }
        if (text.starts_with('@')) {
            parse_tag(text, header.name, header.title, header.version);
            continue;
        }
        break;
    }
    if (header.name.values.empty()) {
        header.name.set({}, wwiser::path_to_utf8(file.stem()));
    }
    return header;
}

NameBase read_name_base(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("can't open the file");
    }
    return read_name_base_stream(in, file);
}

NameBase read_name_base_text(std::string_view content, const std::filesystem::path& file) {
    std::istringstream in(std::string(content), std::ios::binary);
    return read_name_base_stream(in, file);
}

std::vector<std::filesystem::path> find_name_bases(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
        if (entry.is_regular_file(error) && lowercase(wwiser::path_to_utf8(entry.path().extension())) == kNameBaseExtension) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}

std::size_t add_name_base(wwiser::Names& names, const NameBase& base) {
    std::size_t added = 0;
    for (const auto& name : base.names) {
        if (names.row(wwiser::fnv::hash(name))) {
            continue;
        }
        if (names.add(std::nullopt, name, {}, {}, wwiser::OnRepeat::NoCaps, true)) {
            ++added;
        }
    }
    const auto add_groups = [&names](const std::vector<SyncGroupEntry>& groups, bool state) {
        for (const SyncGroupEntry& entry : groups) {
            const auto group_id = wwiser::fnv::hash(entry.group);
            for (const std::string& value : entry.values) {
                names.add_group_value(group_id, wwiser::fnv::hash(value), state);
            }
        }
    };
    add_groups(base.state_groups, true);
    add_groups(base.switch_groups, false);
    for (const auto& [id, path] : base.media) {
        if (!names.has_source_wav(id) && raw_media_source_wav(&names, id, {}).empty() &&
            names.add_source_wav(id, path)) {
            ++added;
        }
    }
    return added;
}

namespace {

void collect_ids(const wwiser::Node& node, std::unordered_set<std::uint32_t>& ids) {
    if (node.kind() == wwiser::NodeKind::Field) {
        const auto& field = static_cast<const wwiser::Field&>(node);
        if (field.hash_type() != wwiser::HashType::None) {
            if (const auto value = wwiser::as_int(field.value()); value && *value > 0) {
                ids.insert(static_cast<std::uint32_t>(*value));
            }
        }
    }
    for (const auto& child : node.children()) {
        collect_ids(*child, ids);
    }
}

}  // namespace

std::unordered_set<std::uint32_t> hashed_ids(std::span<const wwiser::Root* const> banks) {
    std::unordered_set<std::uint32_t> ids;
    for (const auto* bank : banks) {
        collect_ids(*bank, ids);
    }
    return ids;
}

std::size_t count_found(const NameBase& base, const std::unordered_set<std::uint32_t>& ids,
                        const std::unordered_set<std::uint32_t>& media_ids) {
    const auto media =
        std::ranges::count_if(base.media, [&](const auto& entry) { return media_ids.contains(entry.first); });
    return static_cast<std::size_t>(media) +
           static_cast<std::size_t>(std::ranges::count_if(
               base.names, [&ids](const std::string& name) { return ids.contains(wwiser::fnv::hash(name)); }));
}

}  // namespace wq
