#pragma once

#include <cstddef>
#include <functional>
#include <stop_token>

// Independent tasks on all cores.

namespace wwtools {

// Runs task(i) for every i below `count` on worker threads; once `stop` is
// requested no new task starts. The first exception of a task stops the
// others from starting and is rethrown here after all threads end.
void parallel_for(std::size_t count, const std::function<void(std::size_t)>& task, std::stop_token stop = {});

}  // namespace wwtools
