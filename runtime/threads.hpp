#pragma once

#include "memory.hpp"

#include <cstdint>
#include <vector>

namespace mero {

using Clock = std::vector<uint32_t>;

void releaseClock(Clock &clock);
void acquireClock(const Clock &clock);
void waitForThreads();

}
