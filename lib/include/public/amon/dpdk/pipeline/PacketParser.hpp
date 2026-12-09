/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief Pipeline stage for packet parsing.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#include <amon/PacketParser.hpp>
#include <amon/dpdk/DpdkPacket.hpp>
#include <amon/dpdk/PktBurst.hpp>
#include <amon/dpdk/pipeline/Stage.hpp>
#include <amon/dpdk/pipeline/StreamImpl.hpp>
#include <amon/layers/Layer.hpp>

#include <array>
#include <cstdint>

namespace amon::dpdk::pipeline {

/**
 * @brief Statistics of a PacketParserStream.
 *
 * Protocol counters are taken from the outermost encapsulation level of each packet.
 */
struct PacketParserStats : StreamStats {
    /// Packets for which parsing returned an error.
    uint64_t parseErrors;
    /// Parse errors indexed by layers::LayerError. The LayerError::NONE entry is always zero.
    std::array<uint64_t, static_cast<size_t>(layers::LayerError::LayerError_COUNT)> errorsByType;
    /// Packets with an IPv4 L3 layer.
    uint64_t ipv4Pkts;
    /// Packets with an IPv6 L3 layer.
    uint64_t ipv6Pkts;
    /// Packets with a TCP L4 layer.
    uint64_t tcpPkts;
    /// Packets with a UDP L4 layer.
    uint64_t udpPkts;
    /// Packets with an ICMP or ICMPv6 L4 layer.
    uint64_t icmpPkts;
    /// Packets with more than one encapsulation level.
    uint64_t tunneledPkts;
};

/// @brief Packet parser stream.
class PacketParserStream : public StreamImpl<PacketParserStream, PacketParserStats> {
    friend StreamImpl;

public:
    /**
     * @brief Construct a packet parser stream.
     * @param ctx Context identifying the owning stage and stream.
     * @param config The config used for `amon::PacketParser` construction.
     * @param firstLayer The first layer of the packet (see `amon::PackerParser::parse` docs).
     */
    PacketParserStream(StreamContext ctx, PacketParserConfig config, layers::LayerType firstLayer);

private:
    amon::PacketParser m_packetParser;
    layers::LayerType m_firstLayer;

    /**
     * @brief Parse every packet in a burst and populate its amon::Packet structure.
     *
     * The burst is not consumed by this operation - all packets are kept in the burst.
     *
     * @param burst Packet burst to process.
     */
    void processImpl(PktBurst<DpdkPacket>& burst);
};

/// @brief Packet parser stage.
class PacketParser : public Stage {
public:
    /**
     * @brief Construct the stage.
     * @param ctx Stage context.
     * @param config The config used for `amon::PacketParser` construction.
     * @param firstLayer The first layer of the packet (see `amon::PackerParser::parse` docs).
     */
    PacketParser(
        StageContext ctx,
        PacketParserConfig config = PacketParserConfig {},
        layers::LayerType firstLayer = layers::LayerType::ETHERNET);

    /// @copydoc amon::dpdk::pipeline::Stage::name()
    std::string_view name() const override { return "PacketParser"; }

    /**
     * @brief Create the stream.
     * @param ctx Context of the stream to create.
     */
    void createStream(StreamContext ctx) override;

private:
    PacketParserConfig m_config;
    layers::LayerType m_firstLayer;
};

} // namespace amon::dpdk::pipeline
