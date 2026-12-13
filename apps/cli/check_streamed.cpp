#include "commands.h"

#include "core/event_reports.h"
#include "core/strings.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <exception>
#include <format>
#include <iostream>
#include <map>
#include <set>
#include <unordered_map>

namespace wq::cli {
namespace {

std::uint32_t report_language(std::string_view language) {
    return language.empty() || lowercase(language) == "sfx" ? 0 : wwiser::fnv::hash(language);
}

const wwiser::InfoBank* match_bank(const std::vector<wwiser::InfoBank>& reports, const wwiser::Root& bank,
                                   std::uint32_t language) {
    const auto id = bank.id();
    const auto name = lowercase(bank.bank_name());
    const wwiser::InfoBank* without_language = nullptr;
    for (const auto& report : reports) {
        if ((id && report.id == *id) || (!report.name.empty() && lowercase(report.name) == name)) {
            if (report.language.empty()) {
                without_language = &report;
            } else if (report_language(report.language) == language) {
                return &report;
            }
        }
    }
    return without_language;
}

bool loaded(const Workspace& workspace, std::uint32_t id, std::uint32_t language) {
    return std::ranges::any_of(workspace.locate_media(id), [&](const MediaLocation& copy) {
        return copy.file.kind != FileKind::Bank && copy.size != 0 && workspace.copy_language(copy) == language;
    });
}

std::size_t check_event(const Workspace& workspace, const wwiser::Object& event, const wwiser::InfoEvent& report,
                        std::uint32_t bank_language) {
    std::map<std::uint32_t, std::set<std::uint32_t>> hirc;
    for (const auto& source : workspace.hierarchy().media(event)) {
        if (source.storage != wwiser::MediaStorage::Bank) {
            const auto owner_language = workspace.bank_language(source.owner->root());
            const auto language = owner_language != 0 ? owner_language : bank_language;
            hirc[static_cast<std::uint32_t>(source.source_id)].insert(source.language_specific ? language : 0);
        }
    }

    std::size_t findings = 0;
    const auto print = [&](std::string message) {
        ++findings;
        std::cout << std::format("{} / {} ({}): {}\n", event.root().filename(), report.name, report.id, message);
    };
    const auto& streamed = *report.streamed;
    if (streamed.present) {
        if (*streamed.present != !hirc.empty()) {
            print(*streamed.present ? "report flags streamed media, but none is reachable in loaded HIRC"
                                    : "streamed media reachable in HIRC despite report flag");
        }
        for (const auto& [id, languages] : hirc) {
            for (const auto language : languages) {
                if (!loaded(workspace, id, language)) {
                    const auto name = language == 0 ? "SFX" : workspace.voice_language_name(language);
                    print(std::format("{}.wem ({}): external media from HIRC is not loaded", id, name));
                }
            }
        }
        return findings;
    }

    std::set<std::uint32_t> expected_ids;
    std::set<std::pair<std::uint32_t, std::string>> expected_files;
    for (const auto& file : streamed.files) {
        expected_ids.insert(file.id);
        expected_files.emplace(file.id, lowercase(file.language));
    }
    for (const auto id : expected_ids) {
        if (!hirc.contains(id)) {
            print(std::format("{}.wem: listed in report, unreachable as streamed media in loaded HIRC", id));
        }
    }
    for (const auto& [id, language] : expected_files) {
        bool found = false;
        if (!language.empty()) {
            found = loaded(workspace, id, report_language(language));
        } else if (const auto entry = hirc.find(id); entry != hirc.end()) {
            found = std::ranges::any_of(entry->second, [&](auto lang) { return loaded(workspace, id, lang); });
        } else {
            found = loaded(workspace, id, bank_language) || loaded(workspace, id, 0);
        }
        if (!found) {
            print(std::format("{}.wem ({}): external media from report is not loaded", id,
                              language.empty() ? "unspecified language" : language));
        }
    }
    for (const auto& entry : hirc) {
        const auto id = entry.first;
        if (!expected_ids.contains(id)) {
            print(std::format("{}.wem: reachable as streamed media in HIRC, absent from report list", id));
        }
    }
    return findings;
}

}  // namespace

int check_streamed(const Workspace& workspace) {
    std::unordered_map<std::string, std::vector<wwiser::InfoBank>> cache;
    std::size_t checked = 0;
    std::size_t findings = 0;
    bool read_error = false;
    for (const auto* root : workspace.roots()) {
        const auto report = event_report_path(*root);
        if (!report) {
            continue;
        }
        const auto [it, first] = cache.try_emplace(file_key(*report));
        if (first) {
            try {
                it->second = wwiser::read_info_banks(*report);
            } catch (const std::exception& e) {
                read_error = true;
                std::cerr << e.what() << '\n';
            }
        }
        const auto language = workspace.bank_language(*root);
        const auto* bank = match_bank(it->second, *root, language);
        if (!bank) {
            continue;
        }
        std::unordered_map<std::uint32_t, const wwiser::Object*> events;
        for (const auto* object : wwiser::hirc_items(*root)) {
            if (const auto id = wwiser::Hierarchy::id(*object); object->name() == "CAkEvent" && id) {
                events.try_emplace(static_cast<std::uint32_t>(*id), object);
            }
        }
        std::set<std::uint32_t> seen;
        for (const auto& entry : bank->events) {
            if (!entry.streamed || entry.id == 0 || !seen.insert(entry.id).second) {
                continue;
            }
            ++checked;
            if (const auto event = events.find(entry.id); event != events.end()) {
                findings += check_event(workspace, *event->second, entry, language);
            } else {
                ++findings;
                std::cout << std::format("{} / {} ({}): event from report absent from HIRC in this bank\n",
                                         root->filename(), entry.name, entry.id);
            }
        }
    }
    std::cout << std::format("{} events with ReferencedStreamedFiles checked, {} findings\n", checked, findings);
    return read_error ? 1 : (findings != 0 ? 2 : 0);
}

}  // namespace wq::cli
