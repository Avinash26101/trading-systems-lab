#pragma once
#include <cstdint>

namespace hft {
using OrderId = std::uint64_t;
using Price = std::int64_t;       // fixed-point ticks; e.g. 100.25 -> 10025 with tick=0.01
using Quantity = std::int64_t;
using TimestampNs = std::uint64_t;
}
