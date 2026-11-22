#include "core/name_bases.h"

#include "core/strings.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>
#include <wwiser/value.h>

#include <algorithm>
#include <fstream>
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

// "@tag value" or "@tag:language value". Other tags are skipped, so a base
// written for a newer version still loads.
void read_tag(std::string_view line, std::size_t number, NameBase& base) {
    const auto space = line.find_first_of(kSpaces);
    const std::string_view key = line.substr(1, space == std::string_view::npos ? line.size() - 1 : space - 1);
    const std::string_view value = space == std::string_view::npos ? std::string_view{} : trim(line.substr(space));
    const auto colon = key.find(':');
    const std::string_view tag = key.substr(0, colon);
    const std::string_view language = colon == std::string_view::npos ? std::string_view{} : key.substr(colon + 1);
    if (tag == "name") {
        base.name.set(language, value);
    } else if (tag == "title") {
        base.title.set(language, value);
    } else {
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

NameBase read_name_base(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("can't open the file");
    }
    NameBase base;
    base.file = file;
    std::unordered_set<std::string> seen;
    std::string line;
    for (std::size_t number = 1; std::getline(in, line); ++number) {
        std::string_view text = line;
        if (number == 1 && text.starts_with(kUtf8Bom)) {
            text.remove_prefix(kUtf8Bom.size());
        }
        text = trim(text);
        // Comments and sections, which only keep the file in order.
        if (text.empty() || text.starts_with('#') || (text.starts_with('[') && text.ends_with(']'))) {
            continue;
        }
        if (text.starts_with('@')) {
            read_tag(text, number, base);
            continue;
        }
        if (!hashable(text)) {
            base.rejected_lines.push_back(number);
            continue;
        }
        if (seen.insert(lowercase(text)).second) {
            base.names.emplace_back(text);
        }
    }
    if (base.name.values.empty()) {
        base.name.set({}, wwiser::path_to_utf8(file.stem()));
    }
    return base;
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
        const std::size_t before = names.size();
        names.add(std::nullopt, name, {}, {}, wwiser::OnRepeat::Ignore, true);
        added += names.size() - before;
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

std::size_t count_found(const NameBase& base, const std::unordered_set<std::uint32_t>& ids) {
    return static_cast<std::size_t>(std::ranges::count_if(
        base.names, [&ids](const std::string& name) { return ids.contains(wwiser::fnv::hash(name)); }));
}

}  // namespace wq
