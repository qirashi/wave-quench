// Workspace: the languages of voices, which one plays and is replaced.

#include "core/workspace.h"

#include "core/strings.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <map>
#include <string_view>

namespace wq {
namespace {

constexpr std::string_view kSfx = "sfx";

// The id of a language name, 0 for SFX.
std::uint32_t language_id(std::string_view name) {
    return lowercase(name) == kSfx ? 0 : wwiser::fnv::hash(name);
}

// The banks and loose .wem of a language lie in a folder named after it.
std::string folder_name(const std::filesystem::path& file) {
    return wwiser::path_to_utf8(file.parent_path().filename());
}

}  // namespace

std::uint32_t Workspace::bank_language(std::size_t bank) const {
    const auto language = static_cast<std::uint32_t>(banks_.at(bank).root->lang());
    return language == wwiser::fnv::hash(kSfx) ? 0 : language;
}

std::vector<VoiceLanguage> Workspace::voice_languages() const {
    std::map<std::uint32_t, std::string> names;
    for (const auto& package : packages_) {
        for (const auto& [index, name] : package.package->languages()) {
            if (const auto id = language_id(name); id != 0) {
                names.try_emplace(id, name);
            }
        }
    }
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        const auto id = bank_language(i);
        if (id == 0 || names.contains(id)) {
            continue;
        }
        std::string name = folder_name(banks_[i].input.file);
        if (language_id(name) != id) {
            const wwiser::NameRow* row = names_ ? names_->row(id) : nullptr;
            name = row && row->hashname ? *row->hashname : std::to_string(id);
        }
        names.emplace(id, std::move(name));
    }
    std::vector<VoiceLanguage> languages;
    for (auto& [id, name] : names) {
        languages.push_back({id, std::move(name)});
    }
    std::ranges::sort(languages, [](const VoiceLanguage& a, const VoiceLanguage& b) {
        return lowercase(a.name) < lowercase(b.name);
    });
    return languages;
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
    const auto id = language_id(folder_name(media_.at(location.file.index).input.file));
    return language_names_.contains(id) ? id : 0;
}

void Workspace::index_languages() {
    language_names_.clear();
    for (auto& language : voice_languages()) {
        language_names_.emplace(language.id, std::move(language.name));
    }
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
    return it != language_names_.end() ? it->second : std::to_string(language);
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
