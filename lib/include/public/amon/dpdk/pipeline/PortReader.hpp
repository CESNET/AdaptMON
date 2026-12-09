/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief Pipeline stages for receiving packets from DPDK ports.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#include <amon/dpdk/DpdkPacket.hpp>
#include <amon/dpdk/PktBurst.hpp>
#include <amon/dpdk/Port.hpp>
#include <amon/dpdk/pipeline/Stage.hpp>
#include <amon/dpdk/pipeline/StreamImpl.hpp>

namespace amon::dpdk::pipeline {

/** @brief Statistics of a PortReaderStream. */
struct PortReaderStats : StreamStats {
    /// Packets received.
    uint64_t rxPkts;
    /// Polls that received no packets.
    uint64_t burstsWithZeroPktsRead;
    /// Polls that received more than zero but less than max packets.
    uint64_t burstsWithSomePktsRead;
    /// Polls that filled all free space in the burst, meaning more packets may be waiting.
    uint64_t burstsWithMaxPktsRead;
    /// No poll performed because the burst we got was already full. Does not count towards
    /// `burstsWithZeroPktsRead` nor `burstsWithMaxPktsRead`.
    uint64_t burstsWithNoSpace;
};

/** @brief Per-stream packet processor that receives bursts from a port RX queue. */
class PortReaderStream : public StreamImpl<PortReaderStream, PortReaderStats> {
    friend StreamImpl;

public:
    /**
     * @brief Construct a port reader stream.
     * @param ctx Context identifying the owning stage and stream.
     * @param queue RX queue from which packets are received.
     */
    PortReaderStream(StreamContext ctx, PortRxQueue queue);

private:
    PortRxQueue m_queue;

    /**
     * @brief Receive available packets into a burst.
     * @param burst Burst populated with received packets.
     */
    void processImpl(PktBurst<DpdkPacket>& burst);
};

/** @brief Pipeline stage that assigns a port RX queue to each stream. */
class PortReader : public Stage {
public:
    /**
     * @brief Construct a port reader stage.
     * @param ctx Stage context.
     * @param port Port whose RX queues are used by the stage streams.
     */
    PortReader(StageContext ctx, PortHandle port);

    /// @copydoc amon::dpdk::pipeline::Stage::name()
    std::string_view name() const override { return "PortReader"; }

    /**
     * @brief Create a reader backed by the RX queue matching the stream ID.
     * @param ctx Context of the stream to create.
     */
    void createStream(StreamContext ctx) override;

private:
    PortHandle m_port;
};

} // namespace amon::dpdk::pipeline
