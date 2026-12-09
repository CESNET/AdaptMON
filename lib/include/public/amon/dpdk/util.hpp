/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief DPDK utility functions.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */
#pragma once

#include <cstdint>

namespace amon::dpdk::util {

/**
 * @brief Convert a `tsc` register value into nanoseconds.
 *
 * The value is expected to be obtained from the `tsc` register (i.e. using `rte_rdtsc()`).
 *
 * @param tsc The `tsc` register value.
 * @return The value converted to nanoseconds.
 */
uint64_t tscToNanos(uint64_t tsc);

} // namespace amon::dpdk::util
