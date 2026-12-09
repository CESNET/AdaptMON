/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief Custom stage example.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#include <amon/dpdk/pipeline/Stage.hpp>
#include <amon/dpdk/pipeline/StreamImpl.hpp>

/// @brief Instance that gets initialized per-worker.
class DummyStream : public amon::dpdk::pipeline::StreamImpl<DummyStream> {
    friend StreamImpl;

public:
    /// @brief Construct a dummy stream.
    /// @param ctx Context identifying the owning stage and stream.
    explicit DummyStream(amon::dpdk::pipeline::StreamContext ctx)
        : StreamImpl(ctx)
    {
    }

private:
    /// @brief Do nothing; StreamImpl counts the packets.
    /// @param burst Packet burst to process.
    void processImpl(amon::dpdk::PktBurst<amon::dpdk::DpdkPacket>& burst);
};

/// @brief Instance that gets initialized once.
class DummyStage : public amon::dpdk::pipeline::Stage {
public:
    using amon::dpdk::pipeline::Stage::Stage;

    /// @copydoc amon::dpdk::pipeline::Stage::createStream
    void createStream(amon::dpdk::pipeline::StreamContext ctx) override;

    /// @brief Get number of processed packets by all streams, as of their last stats update.
    /// @return Number of processed packets by all streams.
    uint64_t pktsProcessedTotal() const;

    /// @copydoc amon::dpdk::pipeline::Stage::name()
    std::string_view name() const override { return "Dummy"; }
};
