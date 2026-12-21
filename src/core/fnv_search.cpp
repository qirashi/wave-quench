#include "fnv_search.h"
#include <wwiser/fnv.h>
#include <algorithm>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace wq {
namespace {
constexpr std::uint32_t kPrime = 16777619u;
constexpr std::uint32_t kInverse = 899433627u;
static_assert(kPrime * kInverse == 1u);
constexpr std::size_t kTableLimit = 1u << 20;

struct Half {
    std::uint32_t hash;
    std::uint32_t code;
};

// Only reject obviously unusual names; disabling this keeps the search exhaustive.
bool plausible(const std::string& name) {
    return !name.empty() && name.find("__") == std::string::npos &&
           !(name.front() >= '0' && name.front() <= '9') && !name.ends_with('_');
}

}

void recover_fnv(FnvSearch& job, const std::string& prefix, const std::string& suffix,
             const std::string& alphabet_in, int minimum, int maximum, bool heuristic, std::uint32_t id, const FnvMatch& match) {
    std::string alphabet;
    alphabet.reserve(alphabet_in.size());
    for (char c : alphabet_in) {
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (alphabet.find(c) == std::string::npos) alphabet.push_back(c);
    }
    if (alphabet.empty() || minimum < 0 || maximum > 12 || minimum > maximum) {
        throw std::invalid_argument("invalid FNV search parameters");
    }
    std::mutex callback_mutex;
    auto low = suffix;
    for (char& c : low) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    std::uint32_t target = id;
    for (std::size_t i = low.size(); i > 0; --i) {
        target = (target ^ static_cast<unsigned char>(low.at(i - 1))) * kInverse;
    }
    const std::uint32_t initial = wwiser::fnv::hash(prefix);
    const auto radix = static_cast<std::uint32_t>(alphabet.size());
    for (int length = minimum; length <= maximum && !job.stop; ++length) {
        int left = 0;
        std::uint32_t size = 1;
        while (left < length / 2 && size <= kTableLimit / radix) {
            size *= radix;
            ++left;
        }
        const int right = length - left;
        std::vector<Half> table;
        table.reserve(size);
        const auto build = [&](auto&& self, int depth, std::uint32_t hash, std::uint32_t code) -> void {
            if (job.stop) return;
            if (depth == left) {
                table.push_back({hash, code});
                return;
            }
            for (std::uint32_t i = 0; i < radix && !job.stop; ++i) {
                self(self, depth + 1, (hash * kPrime) ^ static_cast<unsigned char>(alphabet.at(i)),
                     code * radix + i);
            }
        };
        build(build, 0, initial, 0);
        job.checked.fetch_add(table.size(), std::memory_order_relaxed);
        if (job.stop) return;
        std::sort(table.begin(), table.end(), [](const Half& a, const Half& b) { return a.hash < b.hash; });
        std::atomic_uint next{0};
        const auto worker = [&] {
            std::string tail(right, '\0');
            std::uint64_t pending = 0;
            const auto probe = [&](auto&& self, int remaining, std::uint32_t hash) -> void {
                if (job.stop) return;
                if (remaining == 0) {
                    if (++pending == 4096) {
                        job.checked.fetch_add(pending, std::memory_order_relaxed);
                        pending = 0;
                    }
                    auto it = std::lower_bound(table.begin(), table.end(), hash,
                                               [](const Half& entry, std::uint32_t value) { return entry.hash < value; });
                    for (; it != table.end() && it->hash == hash && !job.stop; ++it) {
                        std::string head(left, '\0');
                        auto code = it->code;
                        for (int i = left; i > 0; --i) {
                            head[i - 1] = alphabet.at(code % radix);
                            code /= radix;
                        }
                        const auto name = prefix + head + tail + suffix;
                        if ((!heuristic || plausible(name)) && wwiser::fnv::hash(name) == id) {
                            std::lock_guard lock(callback_mutex);
                            if (!job.stop) match(name);
                        }
                    }
                    return;
                }
                for (char c : alphabet) {
                    if (job.stop) break;
                    tail[remaining - 1] = c;
                    self(self, remaining - 1, (hash ^ static_cast<unsigned char>(c)) * kInverse);
                }
            };
            for (auto i = next++; i < (right ? radix : 1u) && !job.stop; i = next++) {
                if (right) {
                    const char c = alphabet.at(i);
                    tail[right - 1] = c;
                    probe(probe, right - 1, (target ^ static_cast<unsigned char>(c)) * kInverse);
                } else {
                    probe(probe, 0, target);
                }
            }
            job.checked.fetch_add(pending, std::memory_order_relaxed);
        };
        const auto count = std::min(right ? radix : 1u, std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
        std::vector<std::jthread> workers;
        for (unsigned i = 0; i < count; ++i) workers.emplace_back(worker);
    }
}
}

