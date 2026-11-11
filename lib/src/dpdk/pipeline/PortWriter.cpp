/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief DPDK port writer stage implementation.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <amon/dpdk/pipeline/PortWriter.hpp>

namespace amon::dpdk::pipeline {

PortWriterStream::PortWriterStream(StreamContext ctx, PortTxQueue queue)
    : StreamImpl(ctx)
    , m_queue(std::move(queue))
{
}

void PortWriterStream::processImpl(PktBurst<DpdkPacket>& burst)
{
    const auto toTransmit = burst.size();
    m_queue.transmit(burst);
    const auto transmitted = toTransmit - burst.size();

    m_stats.txPkts += transmitted;
    m_stats.burstsWithNoPkts += static_cast<uint64_t>(toTransmit == 0);
    m_stats.burstsWithZeroPktsSent += static_cast<uint64_t>(toTransmit > 0 && transmitted == 0);
    m_stats.burstsWithSomePktsSent
        += static_cast<uint64_t>(transmitted > 0 && transmitted < toTransmit);
    m_stats.burstsWithMaxPktsSent
        += static_cast<uint64_t>(toTransmit > 0 && transmitted == toTransmit);
}

PortWriter::PortWriter(StageContext ctx, PortHandle port)
    : Stage(ctx)
    , m_port(std::move(port))
{
}

void PortWriter::createStream(StreamContext ctx)
{
    addStream<PortWriterStream>(ctx, m_port.txQueue(ctx.id));
}

} // namespace amon::dpdk::pipeline
