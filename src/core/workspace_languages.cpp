// Workspace: the languages of voices, which one plays and is replaced.

#include "core/workspace.h"

#include "core/language_paths.h"
#include "core/strings.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <string_view>

namespace wq {
namespace {

constexpr std::string_view kSfx = "sfx";

// The id of a language name, 0 for SFX.
std::uint32_t language_id(std::string_view name) {
    return name.empty() || lowercase(name) == kSfx ? 0 : wwiser::fnv::hash(name);
}

std::string bank_path_language(const InputFile& input, std::uint32_t id) {
    const auto matches = [id](std::string_view name) { return !name.empty() && wwiser::fnv::hash(name) == id; };
    if (auto folder = language_folder(input, matches); !folder.empty()) {
        return folder;
    }
    auto stem = wwiser::path_to_utf8(input.file.stem());
    if (matches(stem)) {
        return stem;
    }
    // Try path suffixes such as VoicePack_Variant after the individual names.
    return language_folder_suffix(input.file, input.in_folder ? input.base : std::filesystem::path{}, matches);
}

std::string language_label(const InputFile& input, std::uint32_t id) {
    const auto folder = input.file.parent_path();
    auto relative = folder.lexically_relative(input.base);
    if (relative.empty() || relative == "." || *relative.begin() == "..") {
        relative = folder.filename();
    }
    auto label = wwiser::path_to_utf8(relative);
    std::ranges::replace(label, '\\', '/');
    return label.empty() ? std::to_string(id) : std::format("{} [{}]", label, id);
}

}  // namespace

std::uint32_t Workspace::bank_language(std::size_t bank) const {
    const auto language = static_cast<std::uint32_t>(banks_.at(bank).root->lang());
    return language == wwiser::fnv::hash(kSfx) ? 0 : language;
}

std::vector<VoiceLanguage> Workspace::voice_languages() const {
    std::vector<VoiceLanguage> languages;
    languages.reserve(language_names_.size());
    for (const auto& [id, language] : language_names_) {
        languages.push_back(language);
    }
    std::ranges::sort(languages, [](const VoiceLanguage& a, const VoiceLanguage& b) {
        return lowercase(a.name) < lowercase(b.name);
    });
    return languages;
}

std::optional<std::uint32_t> Workspace::find_voice_language(std::string_view name_or_id) const {
    if (name_or_id.empty()) {
        return std::nullopt;
    }
    const auto end = name_or_id.data() + name_or_id.size();
    std::uint32_t id = 0;
    if (const auto parsed = std::from_chars(name_or_id.data(), end, id);
        parsed.ec == std::errc{} && parsed.ptr == end && language_names_.contains(id)) {
        return id;
    }
    const auto name = lowercase(name_or_id);
    for (const auto& [key, language] : language_names_) {
        if (lowercase(language.name) == name) {
            return key;
        }
    }
    id = wwiser::fnv::hash(name);
    return language_names_.contains(id) ? std::optional{id} : std::nullopt;
}

void Workspace::index_languages() {
    language_names_.clear();
    for (const auto& package : packages_) {
        for (const auto& [index, name] : package.package->languages()) {
            if (const auto id = language_id(name); id != 0) {
                language_names_.try_emplace(id, VoiceLanguage{id, name, true});
            }
        }
    }
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        const auto id = bank_language(i);
        if (id == 0 || !known_voice_language_name(id).empty()) {
            continue;
        }
        const auto& input = banks_[i].input;
        auto name = bank_path_language(input, id);
        if (name.empty()) {
            if (const auto* row = names_ ? names_->row(id) : nullptr;
                row && row->hashname && wwiser::fnv::hash(*row->hashname) == id) {
                name = *row->hashname;
            }
        }
        if (!name.empty()) {
            language_names_.insert_or_assign(id, VoiceLanguage{id, std::move(name), true});
        } else if (!language_names_.contains(id)) {
            language_names_.emplace(id, VoiceLanguage{id, language_label(input, id), false});
        }
    }
}

void Workspace::set_voice_language(std::optional<std::uint32_t> language) {
    if (language == 0u) {
        language.reset();
    }
    if (language == voice_language_) {
        return;
    }
    voice_language_ = language;
    // Only the order of the banks depends on it; after opening a folder it
    // often stays the same.
    if (hierarchy_roots() != hierarchy_banks_) {
        index_hierarchy();
    }
}

std::uint32_t Workspace::copy_language(const MediaLocation& location) const {
    switch (location.file.kind) {
        case FileKind::Bank: return bank_language(location.file.index);
        case FileKind::Package: return language_id(language_name(location.file, location.language));
        case FileKind::Media: break;
    }
    const auto name = language_folder(media_.at(location.file.index).input, [&](std::string_view folder) {
        const auto id = language_id(folder);
        return id == 0 || language_names_.contains(id);
    });
    return name.empty() ? 0 : language_id(name);
}

std::uint32_t Workspace::bank_language(const wwiser::Root& bank) const {
    const auto index = bank_index(bank);
    return index ? bank_language(*index) : 0;
}

std::string Workspace::voice_language_name(std::uint32_t language) const {
    if (language == 0) {
        return {};
    }
    const auto it = language_names_.find(language);
    return it != language_names_.end() ? it->second.name : std::to_string(language);
}

std::string_view Workspace::known_voice_language_name(std::uint32_t language) const {
    const auto it = language_names_.find(language);
    return it != language_names_.end() && it->second.verified ? std::string_view(it->second.name) : std::string_view{};
}

bool Workspace::in_voice_language(const MediaLocation& location) const {
    return in_language(location, voice_language_);
}

bool Workspace::in_language(const MediaLocation& location, std::optional<std::uint32_t> language) const {
    if (!language) {
        return true;
    }
    const auto copy = copy_language(location);
    return copy == 0 || copy == *language;
}

std::vector<MediaLocation> Workspace::copies_to_replace(std::int64_t id, const ReplaceScope& scope) const {
    auto copies = locate_media(id);
    if (scope.package_language) {
        std::erase_if(copies, [&](const MediaLocation& copy) {
            return copy.file.kind == FileKind::Package && copy.language != *scope.package_language;
        });
        return copies;
    }
    const auto language = scope.language ? scope.language : voice_language_;
    const auto in = [&](const MediaLocation& copy) { return in_language(copy, language); };
    if (std::ranges::any_of(copies, in)) {
        std::erase_if(copies, [&](const MediaLocation& copy) { return !in(copy); });
    }
    return copies;
}

// With a voice language its banks come first: of the copies of an object in
// several banks the first loaded one is linked, as the game has only the
// banks of its language.
std::vector<const wwiser::Root*> Workspace::hierarchy_roots() const {
    std::vector<const wwiser::Root*> first;
    std::vector<const wwiser::Root*> rest;
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        const bool voiced = voice_language_ && bank_language(i) == *voice_language_;
        (voiced ? first : rest).push_back(banks_[i].root.get());
    }
    first.insert(first.end(), rest.begin(), rest.end());
    return first;
}

}  // namespace wq
