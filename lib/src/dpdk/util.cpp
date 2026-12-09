/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief DPDK utility functions.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <amon/dpdk/util.hpp>

#include <rte_cycles.h>

namespace amon::dpdk::util {

uint64_t tscToNanos(uint64_t tsc)
{
    static const uint64_t hz = rte_get_tsc_hz();
    constexpr uint64_t ns = 1'000'000'000;
    // rem < hz, so rem * ns fits in 64 bits for hz < ~18 GHz
    return ((tsc / hz) * ns) + ((tsc % hz) * ns / hz);
}

} // namespace amon::dpdk::util
