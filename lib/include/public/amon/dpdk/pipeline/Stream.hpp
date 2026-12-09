/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief Base interface and context for pipeline streams.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#include <amon/dpdk/DpdkPacket.hpp>
#include <amon/dpdk/PktBurst.hpp>

#include <cstdint>

namespace amon::dpdk::pipeline {

class Stage;

/** @brief Identifies a stream and its owning stage. */
struct StreamContext {
    /// Stage that owns the stream.
    Stage& stage;
    /// Zero-based stream identifier within the stage.
    uint16_t id;
};

/** @brief Statistics collected by every stream. */
struct StreamStats {
    /// Packets in the bursts passed to process().
    uint64_t inPkts;
    /// Packets left in the bursts after process().
    uint64_t outPkts;
    /// Number of process() calls, including calls with an empty burst.
    uint64_t bursts;
    /// Time of the last stats update in nanoseconds. Derived from the TSC, so it is monotonic but
    /// has an arbitrary epoch: only differences between two updates are meaningful.
    uint64_t lastUpdateNanos;
};

/**
 * @brief Per-worker packet processing unit owned by a Stage.
 *
 * A concrete stream derives from StreamImpl, which implements the statistics part of this
 * interface, and provides processImpl(). Its owning Stage constructs one instance for each worker
 * through addStream():
 * @code
 * class PacketSizeHistogramStream : public StreamImpl<PacketSizeHistogramStream> {
 *     friend StreamImpl;
 *
 * public:
 *     explicit PacketSizeHistogramStream(StreamContext ctx)
 *         : StreamImpl(ctx)
 *     {
 *     }
 *
 *     const std::array<uint64_t, 4>& histogram() const { return m_histogram; }
 *
 * private:
 *     // Packet counts for sizes <=64, 65-512, 513-1500, and >1500 bytes.
 *     std::array<uint64_t, 4> m_histogram {};
 *
 *     void processImpl(PktBurst<DpdkPacket>& burst)
 *     {
 *         for (auto* packet : burst) {
 *             const auto size = rte_pktmbuf_pkt_len(packet->mbuf());
 *             const auto bucket = size <= 64    ? 0
 *                               : size <= 512   ? 1
 *                               : size <= 1'500 ? 2
 *                                               : 3;
 *             ++m_histogram[bucket];
 *         }
 *     }
 * };
 *
 * class PacketSizeHistogram : public Stage {
 * public:
 *     using Stage::Stage;
 *
 * protected:
 *     void createStream(StreamContext ctx) override
 *     {
 *         addStream<PacketSizeHistogramStream>(ctx);
 *     }
 * };
 * @endcode
 */
class Stream {
public:
    /**
     * @brief Construct a stream.
     * @param context Owning stage and stream identifier.
     */
    Stream(StreamContext context);

    /**
     * @brief Process a packet burst.
     * @param burst Burst passed through the pipeline. Implementations may modify its contents.
     */
    virtual void process(PktBurst<DpdkPacket>& burst) = 0;

    /**
     * @brief Update stream stats.
     *
     * This method is automatically called by the pipeline. Its purpose is to atomically update the
     * stats accumulated in `process()` so that they can be retrieved using `basicStats()`.
     *
     * It is called less often than `process()` (by the pipeline runner by default once per
     * 100 ms) so that we avoid these atomic operations on every run of the hot path in `process()`.
     *
     * This method may only be called by the same thread that is calling `process()`.
     */
    virtual void update() = 0;

    /** @brief Destroy the stream. */
    virtual ~Stream() = default;

    /**
     * @brief Get the stage that owns this stream.
     * @return Reference to the owning stage.
     */
    Stage& stage() const { return m_context.stage; }

    /**
     * @brief Get the stream identifier.
     * @return Zero-based identifier within the owning stage.
     */
    uint16_t id() const { return m_context.id; }

    /**
     * @brief Get the basic stats.
     * @return The basic stats.
     */
    virtual StreamStats basicStats() const = 0;

private:
    StreamContext m_context;
};

} // namespace amon::dpdk::pipeline
