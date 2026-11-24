/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief Pipeline stage for packet parsing.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <amon/dpdk/pipeline/PacketParser.hpp>

#include <optional>
#include <variant>

namespace amon::dpdk::pipeline {

static void countProtocols(const Packet& packet, PacketParserStats& stats)
{
    if (packet.layout.empty()) {
        return;
    }

    const auto& outer = packet.layout[0];

    const auto l3Type = (outer.l3 && std::holds_alternative<PacketLayer>(packet.layers[*outer.l3]))
        ? std::get<PacketLayer>(packet.layers[*outer.l3]).type
        : layers::LayerType::UNKNOWN;
    stats.ipv4Pkts += static_cast<uint64_t>(l3Type == layers::LayerType::IPV4);
    stats.ipv6Pkts += static_cast<uint64_t>(l3Type == layers::LayerType::IPV6);

    const auto l4Type = (outer.l4 && std::holds_alternative<PacketLayer>(packet.layers[*outer.l4]))
        ? std::get<PacketLayer>(packet.layers[*outer.l4]).type
        : layers::LayerType::UNKNOWN;
    stats.tcpPkts += static_cast<uint64_t>(l4Type == layers::LayerType::TCP);
    stats.udpPkts += static_cast<uint64_t>(l4Type == layers::LayerType::UDP);
    stats.icmpPkts += static_cast<uint64_t>(
        l4Type == layers::LayerType::ICMP || l4Type == layers::LayerType::ICMPV6);

    stats.tunneledPkts += static_cast<uint64_t>(packet.layout.size() > 1);
}

PacketParserStream::PacketParserStream(
    StreamContext ctx,
    PacketParserConfig config,
    layers::LayerType firstLayer)
    : StreamImpl(ctx)
    , m_packetParser(config)
    , m_firstLayer(firstLayer)
{
}

void PacketParserStream::processImpl(PktBurst<DpdkPacket>& burst)
{
    for (auto& pkt : burst) {
        auto& packet = pkt->packet();
        const auto err = m_packetParser.parse(packet, m_firstLayer);
        if (err != layers::LayerError::NONE) {
            ++m_stats.parseErrors;
            ++m_stats.errorsByType[static_cast<std::size_t>(err)];
        }
        countProtocols(packet, m_stats);
    }
}

PacketParser::PacketParser(
    StageContext ctx,
    PacketParserConfig config,
    layers::LayerType firstLayer)
    : Stage(ctx)
    , m_config(config)
    , m_firstLayer(firstLayer)
{
}

void PacketParser::createStream(StreamContext ctx)
{
    addStream<PacketParserStream>(ctx, m_config, m_firstLayer);
}

} // namespace amon::dpdk::pipeline
