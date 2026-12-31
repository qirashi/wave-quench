#include <wwiser/fnv.h>
#include <wwiser/parser.h>
#include <algorithm>
#include <chrono>
#include <csignal>
#include <format>
#include <fstream>
#include <iostream>
#include <set>
#include <thread>
#include "commands.h"
#include "common.h"
#include "core/fnv_search.h"

namespace wq::cli {
namespace {
volatile std::sig_atomic_t interrupted = 0;
void interrupt(int) {
    interrupted = 1;
}
}  // namespace

int fnv(const Options& options) {
    if (!options.id) {
        if (options.inputs.empty())
            return usage();
        for (const auto& input : options.inputs) {
            const auto name = wwiser::path_to_utf8(input);
            const auto id = wwiser::fnv::hash(name);
            std::cout << std::format("{}\t{}\t0x{:08X}\n", name, id, id);
        }
        return 0;
    }
    const auto bases = resolve_name_bases(options);
    if (!options.inputs.empty() || (options.fnv_bases_only && bases.empty()) || options.fnv_min < 0 ||
        options.fnv_max > 12 || options.fnv_min > options.fnv_max)
        return usage();
    auto alphabet = options.fnv_alphabet;
    for (char& c : alphabet)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    std::sort(alphabet.begin(), alphabet.end());
    alphabet.erase(std::unique(alphabet.begin(), alphabet.end()), alphabet.end());
    if (alphabet.empty() ||
        std::any_of(alphabet.begin(), alphabet.end(), [](unsigned char c) { return c < 32 || c >= 127; }))
        return usage();
    FnvSearch job;
    std::set<std::string> matches;
    const auto id = static_cast<std::uint32_t>(*options.id);
    const auto match = [&](const std::string& name) {
        if (matches.size() < 1000 && matches.insert(name).second) {
            std::cout << name << '\n' << std::flush;
        }
        if (matches.size() >= 1000)
            job.stop = true;
    };
    for (const auto& path : bases) {
        std::ifstream file(path);
        if (!file) {
            std::cerr << "cannot open name base: " << wwiser::path_to_utf8(path) << '\n';
            return 1;
        }
        std::string line;
        while (!job.stop && std::getline(file, line)) {
            if (line.starts_with("\xef\xbb\xbf"))
                line.erase(0, 3);
            const auto first = line.find_first_not_of(" \t\r");
            if (first == std::string::npos)
                continue;
            line = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
            ++job.checked;
            if (line.front() != '#' && line.front() != '@' && wwiser::fnv::hash(line) == id)
                match(line);
        }
    }
    if (!options.fnv_bases_only && !job.stop) {
        interrupted = 0;
        const auto previous = std::signal(SIGINT, interrupt);
        try {
            std::jthread monitor([&](std::stop_token token) {
                while (!token.stop_requested() && !job.stop) {
                    if (interrupted)
                        job.stop = true;
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            });
            recover_fnv(job, options.fnv_prefix, options.fnv_suffix, alphabet, options.fnv_min, options.fnv_max,
                        !options.fnv_no_heuristic, id, match);
        } catch (...) {
            std::signal(SIGINT, previous);
            throw;
        }
        std::signal(SIGINT, previous);
    }
    std::cerr << job.checked.load() << " operations; " << matches.size() << " matches\n";
    if (interrupted)
        return 130;
    return matches.empty() ? 1 : 0;
}
}  // namespace wq::cli
