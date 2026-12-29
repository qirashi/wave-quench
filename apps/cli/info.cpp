// wave-quench-cli info: the files, their objects and .wem.

#include "commands.h"

#include <wwiser/package.h>

#include <format>
#include <iostream>

namespace wq::cli {

int info(const wq::Workspace& workspace) {
    for (const auto& bank : workspace.banks()) {
        const auto& root = *bank.root;
        const auto media = workspace.file_media({wq::FileKind::Bank, workspace.bank_index(root).value()});
        std::cout << std::format("{}: bank v{}, id {}, {} errors, {} .wem\n", root.filename(), root.version(),
                                 root.id().value_or(0), root.error_count(), media.size());
    }
    for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
        const auto& package = *workspace.packages()[i].package;
        std::cout << std::format("{}: package v{}, {} banks, {} .wem, {} externals, {} languages\n",
                                 workspace.file_name({wq::FileKind::Package, i}), package.version(),
                                 package.entries(wwiser::PackageTable::Banks).size(),
                                 package.entries(wwiser::PackageTable::Sounds).size(),
                                 package.entries(wwiser::PackageTable::Externals).size(), package.languages().size());
    }
    if (!workspace.media_files().empty()) {
        std::cout << workspace.media_files().size() << " loose .wem\n";
    }
    const auto coverage = workspace.coverage();
    std::cout << std::format("names: {} of {} objects\n", coverage.named, coverage.total);
    if (coverage.events_total > 0) {
        std::cout << std::format("event names: {} of {} events\n", coverage.events_named, coverage.events_total);
    }
    return 0;
}

}  // namespace wq::cli
