#pragma once

#include "memory.hpp"

#include <cstdint>
#include <vector>

namespace trust {

using Clock = std::vector<uint32_t>;

void releaseClock(Clock &clock);
void acquireClock(const Clock &clock);
void waitForThreads();

}
