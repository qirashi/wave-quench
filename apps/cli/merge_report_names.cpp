#include "commands.h"

#include "core/name_bases.h"
#include "core/strings.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <exception>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>

namespace wq::cli {

int merge_report_names(const Options& options) {
    if (lowercase(wwiser::path_to_utf8(options.output.extension())) != kNameBaseExtension) {
        throw std::runtime_error("merge-report-names requires -o <new.wqn>");
    }
    if (std::filesystem::exists(options.output)) {
        throw std::runtime_error("output already exists: " + wwiser::path_to_utf8(options.output));
    }

    if (options.media) {
        const auto result = import_media_base(options.inputs, options.output);
        std::cout << result.written << " media names written";
        if (result.skipped_conflicts > 0) {
            std::cout << " (" << result.skipped_conflicts << " conflicting IDs skipped)";
        }
        std::cout << '\n';
        return 0;
    }

    std::map<std::uint32_t, std::string> names;
    for (const auto& file : options.inputs) {
        const auto extension = lowercase(wwiser::path_to_utf8(file.extension()));
        wwiser::Names report;
        report.set_unescape_json(true);
        std::optional<std::vector<wwiser::InfoBank>> banks;
        std::exception_ptr parse_error;
        report.set_text_hook([&](const std::filesystem::path& path, std::string_view text) {
            try {
                banks = wwiser::read_info_banks(path, text);
            } catch (const std::exception&) {
                parse_error = std::current_exception();
            }
        });
        const bool read = extension == ".json" ? report.load_soundbanks_json(file)
                                               : extension == ".xml" && report.load_soundbanks_xml(file);
        if (parse_error) {
            std::rethrow_exception(parse_error);
        }
        if (!read || !banks || banks->empty()) {
            throw std::runtime_error("can't read report: " + wwiser::path_to_utf8(file));
        }
        const auto add = [&](std::int64_t id, const std::string& name) {
            const auto key = lowercase(name);
            if (wwiser::fnv::hash(key) != id ||
                (!wwiser::fnv::is_hashable(key) && !wwiser::fnv::is_hashable_extended(key))) {
                return;
            }
            const auto [it, fresh] = names.try_emplace(static_cast<std::uint32_t>(id), name);
            if (!fresh && lowercase(it->second) != key) {
                it->second.clear();  // ambiguous FNV ID
            }
        };
        for (const auto& [id, row] : report.rows()) {
            if (row.hashname) {
                add(id, *row.hashname);
            }
            for (const auto& alias : row.hashnames) {
                add(id, alias);
            }
        }
        // Older reports give only an event name. read_info_banks fills its ID according to Wwise's hash.
        for (const auto& bank : *banks) {
            for (const auto& event : bank.events) {
                if (!event.name.empty()) {
                    add(event.id, event.name);
                }
            }
        }
    }
    std::vector<std::string> merged;
    for (auto& [id, name] : names) {
        if (!name.empty()) {
            merged.push_back(std::move(name));
        }
    }
    if (merged.empty()) {
        throw std::runtime_error("no unambiguous hashed names in the reports");
    }
    std::ranges::sort(merged, {}, [](const std::string& name) { return lowercase(name); });
    std::ofstream out(options.output, std::ios::binary);
    for (const auto& name : merged) {
        out << name << '\n';
    }
    out.close();
    if (!out) {
        throw std::runtime_error("can't write " + wwiser::path_to_utf8(options.output));
    }
    std::cout << merged.size() << " names written\n";
    return 0;
}

}  // namespace wq::cli
