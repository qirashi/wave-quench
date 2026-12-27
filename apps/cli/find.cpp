// wave-quench-cli find: the banks of folders with an event, by their SoundbanksInfo reports.

#include "commands.h"
#include "common.h"

#include <filesystem>
#include <format>
#include <iostream>

namespace wq::cli {

int find(const Options& options) {
    if (!options.event) {
        return usage();
    }
    std::size_t total = 0;
    for (const auto& path : options.inputs) {
        const auto index = event_index(std::filesystem::is_directory(path) ? path : path.parent_path());
        const auto hits = index.find(*options.event, SIZE_MAX);
        for (const auto hit : hits) {
            std::cout << hit_line(index, hit) << '\n';
        }
        total += hits.size();
        if (const auto absent = index.find(*options.event, SIZE_MAX, true).size() - hits.size(); absent != 0) {
            std::cerr << std::format("{} more in banks the folder doesn't have (other languages?)\n", absent);
        }
    }
    std::cout << std::format("{} found\n", total);
    return total == 0 ? 1 : 0;
}

}  // namespace wq::cli
