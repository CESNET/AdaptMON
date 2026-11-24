/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief DPDK port reader stage implementation.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <amon/dpdk/pipeline/PortReader.hpp>

namespace amon::dpdk::pipeline {

PortReaderStream::PortReaderStream(StreamContext ctx, PortRxQueue queue)
    : StreamImpl(ctx)
    , m_queue(std::move(queue))
{
}

void PortReaderStream::processImpl(PktBurst<DpdkPacket>& burst)
{
    const auto available = burst.available();
    const auto oldSize = burst.size();
    m_queue.receive(burst);
    const auto received = burst.size() - oldSize;

    m_stats.rxPkts += received;
    m_stats.burstsWithNoSpace += static_cast<uint64_t>(available == 0);
    m_stats.burstsWithZeroPktsRead += static_cast<uint64_t>(available > 0 && received == 0);
    m_stats.burstsWithSomePktsRead += static_cast<uint64_t>(received > 0 && received < available);
    m_stats.burstsWithMaxPktsRead += static_cast<uint64_t>(available > 0 && received == available);
}

PortReader::PortReader(StageContext ctx, PortHandle port)
    : Stage(ctx)
    , m_port(std::move(port))
{
}

void PortReader::createStream(StreamContext ctx)
{
    addStream<PortReaderStream>(ctx, m_port.rxQueue(ctx.id));
}

} // namespace amon::dpdk::pipeline
