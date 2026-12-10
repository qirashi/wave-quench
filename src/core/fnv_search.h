#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace wq {
struct FnvSearch {
    std::atomic_bool stop{false};
    std::atomic_uint64_t checked{0};
};
using FnvMatch = std::function<void(const std::string&)>;
void recover_fnv(FnvSearch& job, const std::string& prefix, const std::string& suffix,
                 const std::string& alphabet, int minimum, int maximum, bool heuristic,
                 std::uint32_t id, const FnvMatch& match);
}

