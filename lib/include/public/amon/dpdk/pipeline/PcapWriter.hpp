/**
 * @file
 * @author Michal Sedlak <sedlakm@cesnet.cz>
 * @brief Pipeline stages for writing packet streams to PCAP files.
 * @copyright Copyright (c) 2026 CESNET, z.s.p.o.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#pragma once

#include <amon/dpdk/DpdkPacket.hpp>
#include <amon/dpdk/PktBurst.hpp>
#include <amon/dpdk/pipeline/Stage.hpp>
#include <amon/dpdk/pipeline/StreamImpl.hpp>
#include <amon/util/Pcap.hpp>

namespace amon::dpdk::pipeline {

/** @brief Statistics of a PcapWriterStream. */
struct PcapWriterStats : StreamStats {
    /// Bytes of packet data written to the file.
    uint64_t writtenBytes;
};

/** @brief Per-stream packet processor that writes packets to a PCAP file. */
class PcapWriterStream : public StreamImpl<PcapWriterStream, PcapWriterStats> {
    friend StreamImpl;

public:
    /**
     * @brief Construct a PCAP writer stream.
     * @param ctx Context identifying the owning stage and stream.
     * @param filename Path of the PCAP file to write.
     */
    PcapWriterStream(StreamContext ctx, const std::string& filename);

private:
    amon::util::PcapWriter m_writer;

    /**
     * @brief Write every packet in a burst to the output file.
     *
     * The burst is not consumed by this operation - all packets are kept in the burst.
     *
     * @param burst Packet burst to write.
     */
    void processImpl(PktBurst<DpdkPacket>& burst);
};

/** @brief Pipeline stage that creates one PCAP output file per stream. */
class PcapWriter : public Stage {
public:
    /**
     * @brief Construct a PCAP writer stage.
     * @param ctx Stage context.
     * @param outputFilePattern Format string used to produce each stream's output filename. The
     * stream ID is supplied as the first formatting argument.
     */
    PcapWriter(StageContext ctx, std::string outputFilePattern);

    /// @copydoc amon::dpdk::pipeline::Stage::name()
    std::string_view name() const override { return "PcapWriter"; }

    /**
     * @brief Create the PCAP writer for a stream.
     * @param ctx Context of the stream to create.
     */
    void createStream(StreamContext ctx) override;

private:
    std::string m_outputFilePattern;
};

} // namespace amon::dpdk::pipeline
