/*
 * Copyright (C) 2017-2020  The Project X-Ray Authors.
 *
 * Use of this source code is governed by a ISC-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/ISC
 *
 * SPDX-License-Identifier: ISC
 */
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include <absl/types/span.h>
#include <gtest/gtest.h>
#include <prjxray/memory_mapped_file.h>
#include <prjxray/xilinx/architectures.h>
#include <prjxray/xilinx/bitstream_reader.h>
#include <prjxray/xilinx/configuration.h>
#include <prjxray/xilinx/configuration_packet.h>
#include <prjxray/xilinx/configuration_register.h>
#include <prjxray/xilinx/frames.h>
#include <yaml-cpp/yaml.h>

using namespace prjxray::xilinx;

TEST(ConfigurationTest, ConstructFromPacketsWithSingleFrame) {
	std::vector<Series7::FrameAddress> test_part_addresses;
	test_part_addresses.push_back(0x4567);
	test_part_addresses.push_back(0x4568);

	xc7series::Part test_part(0x1234, test_part_addresses);

	std::vector<uint32_t> idcode{0x1234};
	std::vector<uint32_t> cmd{0x0001};
	std::vector<uint32_t> frame_address{0x4567};
	std::vector<uint32_t> frame(101, 0xAA);

	std::vector<ConfigurationPacket<Series7::ConfRegType>> packets{
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::IDCODE,
	        absl::MakeSpan(idcode),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::FAR,
	        absl::MakeSpan(frame_address),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::CMD,
	        absl::MakeSpan(cmd),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::FDRI,
	        absl::MakeSpan(frame),
	    },
	};

	auto test_config =
	    Configuration<Series7>::InitWithPackets(test_part, packets);
	ASSERT_TRUE(test_config.ok());

	EXPECT_EQ(test_config->part().idcode(), static_cast<uint32_t>(0x1234));
	EXPECT_EQ(test_config->frames().size(), static_cast<size_t>(1));
	EXPECT_EQ(test_config->frames().at(0x4567), frame);
}

TEST(ConfigurationTest, IdcodeMismatchIsReturnedAsError) {
	std::vector<Series7::FrameAddress> test_part_addresses{0x4567};
	xc7series::Part test_part(0x1234, test_part_addresses);

	std::vector<uint32_t> idcode{0x5678};
	std::vector<ConfigurationPacket<Series7::ConfRegType>> packets{
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::IDCODE,
	        absl::MakeSpan(idcode),
	    },
	};

	testing::internal::CaptureStderr();
	auto test_config =
	    Configuration<Series7>::InitWithPackets(test_part, packets);
	EXPECT_EQ(testing::internal::GetCapturedStderr(), "");

	ASSERT_FALSE(test_config.ok());
	EXPECT_EQ(test_config.status().code(),
	          absl::StatusCode::kInvalidArgument);
	EXPECT_EQ(test_config.status().message(),
	          "Bitstream IDCODE 0x00005678 does not match the part's "
	          "IDCODE 0x00001234");
}

TEST(ConfigurationTest, ConstructFromPacketsWithAutoincrement) {
	std::vector<xc7series::FrameAddress> test_part_addresses;
	for (int ii = 0x4560; ii < 0x4570; ++ii) {
		test_part_addresses.push_back(ii);
	}
	for (int ii = 0x4580; ii < 0x4590; ++ii) {
		test_part_addresses.push_back(ii);
	}

	xc7series::Part test_part(0x1234, test_part_addresses);

	std::vector<uint32_t> idcode{0x1234};
	std::vector<uint32_t> cmd{0x0001};
	std::vector<uint32_t> frame_address{0x456F};
	std::vector<uint32_t> frame(202, 0xAA);
	std::fill_n(frame.begin() + 101, 101, 0xBB);

	std::vector<ConfigurationPacket<Series7::ConfRegType>> packets{
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::IDCODE,
	        absl::MakeSpan(idcode),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::FAR,
	        absl::MakeSpan(frame_address),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::CMD,
	        absl::MakeSpan(cmd),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::FDRI,
	        absl::MakeSpan(frame),
	    },
	};

	auto test_config =
	    Configuration<Series7>::InitWithPackets(test_part, packets);
	ASSERT_TRUE(test_config.ok());

	absl::Span<uint32_t> frame_span(frame);
	EXPECT_EQ(test_config->part().idcode(), static_cast<uint32_t>(0x1234));
	EXPECT_EQ(test_config->frames().size(), static_cast<size_t>(2));
	EXPECT_EQ(test_config->frames().at(0x456F),
	          std::vector<uint32_t>(101, 0xAA));
	EXPECT_EQ(test_config->frames().at(0x4580),
	          std::vector<uint32_t>(101, 0xBB));
}

TEST(ConfigurationTest,
     DebugAndPerFrameCrcBitstreamsProduceEqualConfigurations) {
	auto part = xc7series::Part::FromFile("configuration_test.yaml");
	ASSERT_TRUE(part);

	auto debug_bitstream = prjxray::MemoryMappedFile::InitWithFile(
	    "configuration_test.debug.bit");
	ASSERT_TRUE(debug_bitstream);

	auto debug_reader = BitstreamReader<Series7>::InitWithBytes(
	    debug_bitstream->as_bytes());
	ASSERT_TRUE(debug_reader);

	auto debug_configuration =
	    Configuration<Series7>::InitWithPackets(*part, *debug_reader);
	ASSERT_TRUE(debug_configuration.ok());

	auto perframecrc_bitstream = prjxray::MemoryMappedFile::InitWithFile(
	    "configuration_test.perframecrc.bit");
	ASSERT_TRUE(perframecrc_bitstream);

	auto perframecrc_reader = BitstreamReader<Series7>::InitWithBytes(
	    perframecrc_bitstream->as_bytes());
	ASSERT_TRUE(perframecrc_reader);

	auto perframecrc_configuration =
	    Configuration<Series7>::InitWithPackets(*part, *perframecrc_reader);
	ASSERT_TRUE(perframecrc_configuration.ok());

	for (auto debug_frame : debug_configuration->frames()) {
		auto perframecrc_frame =
		    perframecrc_configuration->frames().find(debug_frame.first);
		if (perframecrc_frame ==
		    perframecrc_configuration->frames().end()) {
			ADD_FAILURE() << debug_frame.first
			              << ": missing in perframecrc bitstream";
			continue;
		}

		for (int ii = 0; ii < 101; ++ii) {
			EXPECT_EQ(perframecrc_frame->second[ii],
			          debug_frame.second[ii])
			    << debug_frame.first << ": word " << ii;
		}
	}

	for (auto perframecrc_frame : perframecrc_configuration->frames()) {
		auto debug_frame =
		    debug_configuration->frames().find(perframecrc_frame.first);
		if (debug_frame == debug_configuration->frames().end()) {
			ADD_FAILURE() << perframecrc_frame.first
			              << ": unexpectedly present in "
			                 "perframecrc bitstream";
		}
	}
}

TEST(ConfigurationTest, DebugAndNormalBitstreamsProduceEqualConfigurations) {
	auto part = xc7series::Part::FromFile("configuration_test.yaml");
	ASSERT_TRUE(part);

	auto debug_bitstream = prjxray::MemoryMappedFile::InitWithFile(
	    "configuration_test.debug.bit");
	ASSERT_TRUE(debug_bitstream);

	auto debug_reader = BitstreamReader<Series7>::InitWithBytes(
	    debug_bitstream->as_bytes());
	ASSERT_TRUE(debug_reader);

	auto debug_configuration =
	    Configuration<Series7>::InitWithPackets(*part, *debug_reader);
	ASSERT_TRUE(debug_configuration.ok());

	auto normal_bitstream =
	    prjxray::MemoryMappedFile::InitWithFile("configuration_test.bit");
	ASSERT_TRUE(normal_bitstream);

	auto normal_reader = BitstreamReader<Series7>::InitWithBytes(
	    normal_bitstream->as_bytes());
	ASSERT_TRUE(normal_reader);

	auto normal_configuration =
	    Configuration<Series7>::InitWithPackets(*part, *normal_reader);
	ASSERT_TRUE(normal_configuration.ok());

	for (auto debug_frame : debug_configuration->frames()) {
		auto normal_frame =
		    normal_configuration->frames().find(debug_frame.first);
		if (normal_frame == normal_configuration->frames().end()) {
			ADD_FAILURE() << debug_frame.first
			              << ": missing in normal bitstream";
			continue;
		}

		for (int ii = 0; ii < 101; ++ii) {
			EXPECT_EQ(normal_frame->second[ii],
			          debug_frame.second[ii])
			    << debug_frame.first << ": word " << ii;
		}
	}

	for (auto normal_frame : normal_configuration->frames()) {
		auto debug_frame =
		    debug_configuration->frames().find(normal_frame.first);
		if (debug_frame == debug_configuration->frames().end()) {
			ADD_FAILURE()
			    << normal_frame.first
			    << ": unexpectedly present in normal bitstream";
		}
	}
}

// Returns the frames of one column, all zero except the bits of
// CFG_CENTER_MID.DCI_IN_USE.
static Frames<Series7>::Frames2Data DciColumn(bool is_bottom_half_rows,
                                              uint8_t row,
                                              uint8_t frame_count) {
	Frames<Series7>::Frames2Data frames;
	for (uint8_t minor = 0; minor < frame_count; ++minor) {
		std::vector<uint32_t> words(101, 0);
		if (minor == 26 || minor == 27) {
			words[67] = 0x03800000;
		}
		frames[xc7series::FrameAddress(xc7series::BlockType::CLB_IO_CLK,
		                               is_bottom_half_rows, row, 24,
		                               minor)] = words;
	}
	return frames;
}

TEST(ConfigurationTest, UsesDciNeedsAllTheBits) {
	EXPECT_TRUE(Configuration<Series7>::usesDci(DciColumn(true, 0, 30)));
	EXPECT_FALSE(Configuration<Series7>::usesDci({}));
	for (uint8_t minor = 26; minor <= 27; ++minor) {
		for (int bit = 23; bit <= 25; ++bit) {
			auto frames = DciColumn(true, 0, 30);
			frames.at(xc7series::FrameAddress(
			    xc7series::BlockType::CLB_IO_CLK, true, 0, 24,
			    minor))[67] &= ~(1u << bit);
			EXPECT_FALSE(Configuration<Series7>::usesDci(frames))
			    << "minor " << int(minor) << " bit " << bit;
		}
	}
}

TEST(ConfigurationTest, UsesDciOnlyLooksInTheConfigurationColumn) {
	// BRAM and DSP columns have 28 frames, and CLB columns 36.
	EXPECT_FALSE(Configuration<Series7>::usesDci(DciColumn(true, 0, 28)));
	EXPECT_FALSE(Configuration<Series7>::usesDci(DciColumn(true, 0, 36)));
	// Another row, and the other half.
	EXPECT_FALSE(Configuration<Series7>::usesDci(DciColumn(true, 1, 30)));
	EXPECT_FALSE(Configuration<Series7>::usesDci(DciColumn(false, 0, 30)));
}

TEST(ConfigurationTest, SetMatchCycleWritesTheCor0ValuesOfVivado) {
	// BITSTREAM.STARTUP.MATCH_CYCLE 0 to 6, and NoWait.
	const std::vector<uint32_t> vivado_cor0{
	    0x020031e5, 0x020033e5, 0x020035e5, 0x020037e5,
	    0x020039e5, 0x02003be5, 0x02003de5, 0x02003fe5};
	auto part = absl::optional<xc7series::Part>(
	    xc7series::Part(0x1234, std::vector<xc7series::FrameAddress>{0}));
	for (uint32_t cycle = 0; cycle < vivado_cor0.size(); ++cycle) {
		Series7::ConfigurationPackage package;
		Configuration<Series7>::createConfigurationPackage(
		    package, Configuration<Series7>::PacketData(), part);
		Configuration<Series7>::setMatchCycle(package, cycle);
		std::vector<uint32_t> cor0;
		for (auto& packet : package) {
			if (packet->address() == Series7::ConfRegType::COR0) {
				cor0.push_back(packet->data()[0]);
			}
		}
		EXPECT_EQ(cor0, std::vector<uint32_t>{vivado_cor0[cycle]});
	}
}

TEST(ConfigurationTest, CheckForPaddingFrames) {
	std::vector<xc7series::FrameAddress> test_part_addresses = {
	    xc7series::FrameAddress(xc7series::BlockType::CLB_IO_CLK, false, 0,
	                            0, 0),
	    xc7series::FrameAddress(xc7series::BlockType::CLB_IO_CLK, true, 0,
	                            0, 0),
	    xc7series::FrameAddress(xc7series::BlockType::CLB_IO_CLK, true, 1,
	                            0, 0),
	    xc7series::FrameAddress(xc7series::BlockType::BLOCK_RAM, false, 0,
	                            0, 0),
	    xc7series::FrameAddress(xc7series::BlockType::BLOCK_RAM, false, 1,
	                            0, 0)};

	auto test_part = absl::optional<xc7series::Part>(
	    xc7series::Part(0x1234, test_part_addresses));

	Frames<Series7> frames;
	frames.getFrames().emplace(std::make_pair(
	    test_part_addresses.at(0), std::vector<uint32_t>(101, 0xAA)));
	frames.getFrames().emplace(std::make_pair(
	    test_part_addresses.at(1), std::vector<uint32_t>(101, 0xBB)));
	frames.getFrames().emplace(std::make_pair(
	    test_part_addresses.at(2), std::vector<uint32_t>(101, 0xCC)));
	frames.getFrames().emplace(std::make_pair(
	    test_part_addresses.at(3), std::vector<uint32_t>(101, 0xDD)));
	frames.getFrames().emplace(std::make_pair(
	    test_part_addresses.at(4), std::vector<uint32_t>(101, 0xEE)));
	ASSERT_EQ(frames.getFrames().size(), 5);

	Configuration<Series7>::PacketData packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), test_part);
	// createType2ConfigurationPacketData should detect 4
	// row/half/block_type switches thus add 4*2 padding frames  moreover 2
	// extra padding frames are added at the end of the creation of the data
	// overall this gives us: 5(real frames) + 4*2 + 2 = 15 frames, which is
	// 15 * 101 = 1515 words
	EXPECT_EQ(packet_data.size(), 15 * 101);

	std::vector<uint32_t> idcode{0x1234};
	std::vector<uint32_t> cmd{0x0001};
	std::vector<uint32_t> frame_address{0x0};

	std::vector<ConfigurationPacket<Series7::ConfRegType>> packets{
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::IDCODE,
	        absl::MakeSpan(idcode),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::FAR,
	        absl::MakeSpan(frame_address),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::CMD,
	        absl::MakeSpan(cmd),
	    },
	    {
	        static_cast<unsigned int>(0x1),
	        ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
	        Series7::ConfRegType::FDRI,
	        absl::MakeSpan(packet_data),
	    },
	};

	auto test_config =
	    Configuration<Series7>::InitWithPackets(*test_part, packets);
	ASSERT_EQ(test_config->frames().size(), 5);
	for (auto& frame : test_config->frames()) {
		EXPECT_EQ(frame.second, frames.getFrames().at(frame.first));
	}
}

TEST(ConfigurationTest, SpiReadOptionsMatchVivado) {
	auto test_part = absl::optional<xc7series::Part>(xc7series::Part(
	    0x1234,
	    std::vector<xc7series::FrameAddress>{xc7series::FrameAddress(
	        xc7series::BlockType::CLB_IO_CLK, false, 0, 0, 0)}));
	Configuration<Series7>::PacketData packet_data(101, 0);

	// The BSPI values Vivado 2025.2 writes for
	// BITSTREAM.CONFIG.SPI_BUSWIDTH 1, 2 and 4, without and with
	// BITSTREAM.CONFIG.SPI_32BIT_ADDR YES.
	const struct {
		int bus_width;
		bool address_32bit;
		uint32_t bspi;
	} cases[] = {
	    {1, false, 0x0000000B}, {2, false, 0x0000013B},
	    {4, false, 0x0000026B}, {1, true, 0x0000000C},
	    {2, true, 0x0000013C},  {4, true, 0x0000026C},
	};
	for (const auto& c : cases) {
		Series7::ConfigurationPackage plain;
		Configuration<Series7>::createConfigurationPackage(
		    plain, packet_data, test_part);
		Series7::ConfigurationPackage spi;
		Configuration<Series7>::createConfigurationPackage(
		    spi, packet_data, test_part);
		Configuration<Series7>::addSpiReadOptions(spi, c.bus_width,
		                                          c.address_32bit);

		// The first packet stays, then BSPI, CMD BSPI_READ and a
		// NOP, then the rest unchanged.
		ASSERT_EQ(spi.size(), plain.size() + 3);
		EXPECT_EQ(spi[0]->opcode(), plain[0]->opcode());
		EXPECT_EQ(
		    spi[1]->opcode(),
		    ConfigurationPacket<Series7::ConfRegType>::Opcode::Write);
		EXPECT_EQ(spi[1]->address(), Series7::ConfRegType::BSPI);
		ASSERT_EQ(spi[1]->data().size(), 1);
		EXPECT_EQ(spi[1]->data()[0], c.bspi);
		EXPECT_EQ(spi[2]->address(), Series7::ConfRegType::CMD);
		ASSERT_EQ(spi[2]->data().size(), 1);
		EXPECT_EQ(spi[2]->data()[0], 0x12u);
		EXPECT_EQ(
		    spi[3]->opcode(),
		    ConfigurationPacket<Series7::ConfRegType>::Opcode::NOP);
		for (size_t i = 1; i < plain.size(); i++) {
			EXPECT_EQ(spi[i + 3]->address(), plain[i]->address());
			EXPECT_EQ(spi[i + 3]->data(), plain[i]->data());
		}
	}
	Series7::ConfigurationPackage bad;
	EXPECT_THROW(Configuration<Series7>::addSpiReadOptions(bad, 3, false),
	             std::invalid_argument);
}

TEST(ConfigurationTest, ConfigRateMatchesVivado) {
	auto test_part = absl::optional<xc7series::Part>(xc7series::Part(
	    0x1234,
	    std::vector<xc7series::FrameAddress>{xc7series::FrameAddress(
	        xc7series::BlockType::CLB_IO_CLK, false, 0, 0, 0)}));
	Configuration<Series7>::PacketData packet_data(101, 0);

	// The COR0 values Vivado 2025.2 writes for each
	// BITSTREAM.CONFIG.CONFIGRATE; 3 MHz is also the default.
	const std::map<int, uint32_t> cor0{
	    {3, 0x02003FE5},  {6, 0x02203FE5},  {9, 0x02023FE5},
	    {12, 0x02403FE5}, {16, 0x02223FE5}, {22, 0x02083FE5},
	    {26, 0x02243FE5}, {33, 0x02423FE5}, {40, 0x02163FE5},
	    {50, 0x022A3FE5}, {66, 0x02303FE5},
	};
	auto find_cor0 = [](const Series7::ConfigurationPackage& packets) {
		for (auto& packet : packets) {
			if (packet->address() == Series7::ConfRegType::COR0) {
				return packet->data()[0];
			}
		}
		return 0u;
	};
	Series7::ConfigurationPackage plain;
	Configuration<Series7>::createConfigurationPackage(plain, packet_data,
	                                                   test_part);
	EXPECT_EQ(find_cor0(plain), cor0.at(3));
	for (const auto& c : cor0) {
		Series7::ConfigurationPackage packets;
		Configuration<Series7>::createConfigurationPackage(
		    packets, packet_data, test_part);
		Configuration<Series7>::setConfigRate(packets, c.first);
		ASSERT_EQ(packets.size(), plain.size());
		EXPECT_EQ(find_cor0(packets), c.second) << c.first << " MHz";
	}
	Series7::ConfigurationPackage packets;
	Configuration<Series7>::createConfigurationPackage(packets, packet_data,
	                                                   test_part);
	EXPECT_THROW(Configuration<Series7>::setConfigRate(packets, 10),
	             std::invalid_argument);
}
