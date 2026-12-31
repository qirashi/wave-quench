// wave-quench-cli check: diagnose load failures, parse errors, DIDX entries, and audio sources.

#include "commands.h"
#include "common.h"

#include "core/media_checks.h"
#include "core/node_text.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <iostream>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

namespace wq::cli {
namespace {

using wwiser::path_to_utf8;

std::string issue_line(std::string_view bank, std::string_view subject, const wq::Issue& issue) {
    const std::string_view level = wq::is_error(issue.kind) ? "error" : "warning";
    if (subject.empty()) {
        return std::format("{}: {}: {}\n", level, bank, issue_text(issue));
    }
    return std::format("{}: {}: {}: {}\n", level, bank, subject, issue_text(issue));
}

}  // namespace

int check(const Options& options) {
    std::vector<wq::LoadFailure> failures;
    const auto workspace = open_workspace(options, &failures);
    if (workspace.empty() && failures.empty()) {
        std::cerr << "nothing loaded\n";
        return 1;
    }

    std::size_t errors = 0;
    std::size_t warnings = 0;
    const auto record = [&](const wq::Issue& issue, std::string_view bank, std::string_view subject) {
        std::cout << issue_line(bank, subject, issue);
        if (wq::is_error(issue.kind)) {
            ++errors;
        } else {
            ++warnings;
        }
    };

    for (const auto& failure : failures) {
        std::cout << std::format("error: {}: {}\n", path_to_utf8(failure.input.file), failure.reason);
        ++errors;
    }

    std::map<std::pair<std::int64_t, std::uint32_t>, std::vector<wq::StreamedCopy>> streamed_cache;
    const auto streamed_copies = [&](std::int64_t id, std::uint32_t language) -> const std::vector<wq::StreamedCopy>& {
        const auto [it, inserted] = streamed_cache.try_emplace({id, language});
        if (!inserted) {
            return it->second;
        }
        std::vector<wq::MediaLocation> streamed;
        std::ranges::copy_if(workspace.locate_media(id), std::back_inserter(streamed),
                             [](const wq::MediaLocation& copy) { return copy.file.kind != wq::FileKind::Bank; });
        const bool in_language = std::ranges::any_of(
            streamed, [&](const wq::MediaLocation& copy) { return workspace.copy_language(copy) == language; });
        for (const auto& location : streamed) {
            if (!in_language || workspace.copy_language(location) == language) {
                auto bytes = workspace.media_bytes(location);
                it->second.push_back({bytes.size(), std::move(bytes)});
            }
        }
        return it->second;
    };

    for (const auto& bank : workspace.banks()) {
        const auto& root = *bank.root;
        const auto bank_name = root.filename();
        if (root.error_count() > 0) {
            std::cout << std::format("error: {}: {} parse errors\n", bank_name, root.error_count());
            ++errors;
        }
        if (const auto* didx = wwiser::find_object(root, "DIDX")) {
            for (const auto* child : didx->children()) {
                if (child->kind() != wwiser::NodeKind::List || child->name() != "pLoadedMedia") {
                    continue;
                }
                for (const auto* item : child->children()) {
                    if (item->kind() != wwiser::NodeKind::Object || item->name() != "MediaHeader") {
                        continue;
                    }
                    const auto* entry = static_cast<const wwiser::Object*>(item);
                    const auto id = wq::media_entry_id(*entry);
                    if (const auto problem = wq::check_media_entry(root, *entry, !workspace.media_owners(id).empty())) {
                        wq::Issue issue;
                        issue.kind = problem->kind;
                        issue.after = problem->wem;
                        issue.media = problem->media;
                        issue.found = problem->found;
                        issue.expected = problem->expected;
                        record(issue, bank_name, std::format("{}.wem", id));
                    }
                }
            }
        }
        const auto language = workspace.bank_language(root);
        for (const auto* object : wwiser::hirc_items(root)) {
            for (const auto& source : wwiser::Hierarchy::sources(*object)) {
                const auto& outside = streamed_copies(source.source_id, language);
                auto problem = wq::check_source(source, workspace.hierarchy(), outside);
                if (!problem) {
                    problem = wq::check_streamed_source(source, outside);
                }
                const auto subject = std::format("{}: {}.wem", wq::owner_text(*source.owner), source.source_id);
                if (problem) {
                    wq::Issue issue;
                    issue.kind = problem->kind;
                    issue.after = problem->wem;
                    issue.media = problem->media;
                    issue.found = problem->found;
                    issue.expected = problem->expected;
                    issue.owner = wq::owner_text(*source.owner);
                    record(issue, bank_name, subject);
                } else if (source.storage != wwiser::MediaStorage::Bank && outside.empty()) {
                    std::cout << std::format("warning: {}: {}: streamed file is not loaded\n", bank_name, subject);
                    ++warnings;
                }
            }
        }
    }

    std::cout << std::format("{} banks, {} packages checked: {} errors, {} warnings\n", workspace.banks().size(),
                             workspace.packages().size(), errors, warnings);
    return errors > 0 ? 2 : 0;
}

}  // namespace wq::cli
