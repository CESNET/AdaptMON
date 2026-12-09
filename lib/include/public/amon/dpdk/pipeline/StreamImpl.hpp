/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief CRTP base for pipeline streams that collects per-stream statistics.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */
#pragma once

#include <amon/dpdk/DpdkPacket.hpp>
#include <amon/dpdk/PktBurst.hpp>
#include <amon/dpdk/pipeline/Stream.hpp>
#include <amon/dpdk/util.hpp>
#include <amon/types/SeqLock.hpp>

#include <type_traits>

#include <rte_cycles.h>

namespace amon::dpdk::pipeline {

/**
 * @brief CRTP base for concrete streams.
 *
 * Implements Stream::process() by forwarding the burst to `Derived::processImpl()` and counting
 * the packets entering and leaving it. The derived stream can extend the statistics by passing its
 * own @p Stats type and updating the extra fields through `m_stats` from `processImpl()`.
 *
 * @code
 * struct MyStats : StreamStats {
 *     uint64_t errors;
 * };
 *
 * class MyStream : public StreamImpl<MyStream, MyStats> {
 * public:
 *     explicit MyStream(StreamContext ctx)
 *         : StreamImpl(ctx)
 *     {
 *     }
 *
 * private:
 *     friend StreamImpl;
 *
 *     void processImpl(PktBurst<DpdkPacket>& burst) { ... }
 * };
 * @endcode
 *
 * @tparam Derived Concrete stream type. Must provide `void processImpl(PktBurst<DpdkPacket>&)`.
 * @tparam Stats Statistics type. Must be StreamStats or a trivially copyable type derived from it.
 */
template <typename Derived, typename Stats = StreamStats>
class StreamImpl : public Stream {
    static_assert(std::is_base_of_v<StreamStats, Stats>, "Stats must derive from StreamStats");

public:
    /**
     * @brief Process a burst through `Derived::processImpl()` and count packets.
     * @param burst Burst passed through the pipeline.
     */
    void process(PktBurst<DpdkPacket>& burst) override
    {
        const auto inPkts = burst.size();
        static_cast<Derived&>(*this).processImpl(burst);
        const auto outPkts = burst.size();

        m_stats.inPkts += inPkts;
        m_stats.outPkts += outPkts;
        m_stats.bursts += 1;
    }

    /**
     * @brief Publish the current statistics for readers.
     * @note Must be called from the thread that runs process().
     */
    void update() override
    {
        m_stats.lastUpdateNanos = amon::dpdk::util::tscToNanos(rte_rdtsc());
        m_statsCopy->store(m_stats);
    }

    /**
     * @brief Get the basic stats as of the last update().
     * @return The basic stats.
     */
    StreamStats basicStats() const override { return m_statsCopy->load(); }

    /**
     * @brief Get the extended stats as of the last update().
     * @return The extended stats.
     */
    Stats extendedStats() const
        requires(!std::is_same_v<Stats, StreamStats>)
    {
        return m_statsCopy->load();
    }

protected:
    /// Live statistics, updated by the processing thread.
    Stats m_stats {}; // NOLINT(misc-non-private-member-variables-in-classes)

    /**
     * @brief Construct the stream.
     *
     * Protected rather than private + `friend Derived`, so that the derived stream does not get
     * access to the private members of this class.
     *
     * @param context Owning stage and stream identifier.
     */
    StreamImpl(StreamContext context) // NOLINT(bugprone-crtp-constructor-accessibility)
        : Stream(context)
        , m_statsCopy(std::make_unique<types::SeqLock<Stats>>())
    {
    }

private:
    std::unique_ptr<types::SeqLock<Stats>> m_statsCopy;
};

} // namespace amon::dpdk::pipeline
