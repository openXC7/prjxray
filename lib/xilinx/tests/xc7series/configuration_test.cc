/*
 * Copyright (C) 2017-2020  The Project X-Ray Authors.
 *
 * Use of this source code is governed by a ISC-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/ISC
 *
 * SPDX-License-Identifier: ISC
 */
#include <algorithm>
#include <cstdint>
#include <deque>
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
#include <prjxray/xilinx/configuration_packet_with_payload.h>
#include <prjxray/xilinx/configuration_register.h>
#include <prjxray/xilinx/frames.h>
#include <prjxray/xilinx/xc7series/command.h>
#include <prjxray/xilinx/xc7series/crc.h>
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

// A write to a register. The packets and the configuration point to its words.
struct RegisterWrite {
	Series7::ConfRegType reg;
	std::vector<uint32_t> words;
};

template <typename ArchType>
static absl::StatusOr<Configuration<ArchType>> ReadWrites(
    const xc7series::Part& part,
    const std::vector<RegisterWrite>& writes) {
	std::vector<ConfigurationPacket<Series7::ConfRegType>> packets;
	for (const auto& write : writes) {
		packets.emplace_back(
		    TYPE1,
		    ConfigurationPacket<Series7::ConfRegType>::Opcode::Write,
		    write.reg, absl::MakeConstSpan(write.words));
	}
	return Configuration<ArchType>::InitWithPackets(part, packets);
}

// An FDRI write of frames that have the same value in all their words.
static RegisterWrite FrameData(const std::vector<uint32_t>& values) {
	std::vector<uint32_t> words;
	for (uint32_t value : values) {
		words.insert(words.end(), Series7::words_per_frame, value);
	}
	return {Series7::ConfRegType::FDRI, words};
}

static RegisterWrite Mfwr(size_t words) {
	return {Series7::ConfRegType::MFWR, std::vector<uint32_t>(words, 0)};
}

// The writes are in the order of a bitstream that Vivado 2026.1 compresses.
TEST(ConfigurationTest, ConstructFromPacketsWithCopiedFrames) {
	using Reg = Series7::ConfRegType;
	const uint32_t kRow1 = 1 << 17;
	const uint32_t kBlockRam = 1 << 23;
	// Two rows and a row of block RAM, with six frames each.
	const std::map<uint32_t, uint32_t> expected{
	    {0, 0},
	    {1, 0xA},
	    {2, 0xB},
	    {3, 0xA},
	    {4, 0},
	    {5, 0xC},
	    {kRow1, 0xC},
	    {kRow1 + 1, 0xD},
	    {kRow1 + 2, 0xE},
	    {kRow1 + 3, 1},
	    {kRow1 + 4, 2},
	    {kRow1 + 5, 3},
	    {kBlockRam, 0},
	    {kBlockRam + 1, 0},
	    {kBlockRam + 2, 4},
	    {kBlockRam + 3, 0},
	    {kBlockRam + 4, 0},
	    {kBlockRam + 5, 0xA},
	};
	std::vector<xc7series::FrameAddress> addresses;
	for (const auto& frame : expected) {
		addresses.push_back(frame.first);
	}
	const xc7series::Part part(0x1234, addresses);

	const std::vector<RegisterWrite> writes{
	    {Reg::IDCODE, {0x1234}},
	    {Reg::FAR, {0}},
	    {Reg::CMD, {1}},
	    FrameData({0}),
	    {Reg::CMD, {2}},
	    Mfwr(8),
	    {Reg::FAR, {4}},
	    Mfwr(4),
	    {Reg::CMD, {1}},
	    {Reg::FAR, {1}},
	    FrameData({0xA}),
	    {Reg::CMD, {2}},
	    Mfwr(8),
	    {Reg::FAR, {3}},
	    Mfwr(4),
	    // The padding is at the address of the copy in frame 3.
	    {Reg::CMD, {1}},
	    {Reg::FAR, {2}},
	    FrameData({0xB, 0}),
	    // Two frames of padding between rows. The last frame, the first of
	    // the block RAM, has copies.
	    {Reg::CMD, {1}},
	    {Reg::FAR, {5}},
	    {Reg::FDRI, {}},
	    FrameData({0xC, 0, 0, 0xC, 0xD, 0xE, 1, 2, 3, 0, 0, 0}),
	    {Reg::CMD, {2}},
	    Mfwr(8),
	    {Reg::FAR, {kBlockRam + 1}},
	    Mfwr(4),
	    {Reg::FAR, {kBlockRam + 3}},
	    Mfwr(4),
	    {Reg::FAR, {kBlockRam + 4}},
	    Mfwr(4),
	    {Reg::CMD, {1}},
	    {Reg::FAR, {kBlockRam + 2}},
	    FrameData({4, 0}),
	    // Two frames of padding after the last frame of the part.
	    {Reg::CMD, {1}},
	    {Reg::FAR, {kBlockRam + 5}},
	    FrameData({0xA, 0, 0}),
	    {Reg::CMD, {3}},
	};
	const auto config = ReadWrites<Series7>(part, writes);
	ASSERT_TRUE(config.ok()) << config.status().message();
	EXPECT_EQ(config->frames().size(), expected.size());
	for (const auto& frame : expected) {
		SCOPED_TRACE(frame.first);
		ASSERT_EQ(config->frames().count(frame.first), 1u);
		EXPECT_EQ(config->frames().at(frame.first),
		          std::vector<uint32_t>(101, frame.second));
	}

	// There is no example of how the other architectures use MFWR.
	const auto ultrascale = ReadWrites<UltraScale>(part, writes);
	ASSERT_FALSE(ultrascale.ok());
	EXPECT_EQ(ultrascale.status().code(), absl::StatusCode::kUnimplemented);
}

TEST(ConfigurationTest, UnknownUsesOfMfwrAreReturnedAsErrors) {
	using Reg = Series7::ConfRegType;
	const xc7series::Part part(
	    0x1234, std::vector<xc7series::FrameAddress>{0, 1, 2, 3});
	const RegisterWrite wcfg{Reg::CMD, {1}};
	const RegisterWrite mfw{Reg::CMD, {2}};
	const RegisterWrite lfrm{Reg::CMD, {3}};
	const RegisterWrite far0{Reg::FAR, {0}};
	const RegisterWrite far1{Reg::FAR, {1}};
	const RegisterWrite far2{Reg::FAR, {2}};

	const std::vector<RegisterWrite> known{
	    far0, wcfg, FrameData({5}),    mfw, Mfwr(8), far2, Mfwr(4),
	    wcfg, far1, FrameData({6, 0}), lfrm};
	EXPECT_TRUE(ReadWrites<Series7>(part, known).ok());

	const std::map<std::string, std::vector<RegisterWrite>> unknown{
	    {"no frame", {far0, mfw, Mfwr(8)}},
	    {"no frame, with an address", {mfw, far0, Mfwr(4)}},
	    {"no MFW command",
	     {far0, wcfg, FrameData({5}), Mfwr(8), far2, Mfwr(4)}},
	    {"another size", {far0, wcfg, FrameData({5}), mfw, Mfwr(2)}},
	    {"another size for a copy",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), far2, Mfwr(8)}},
	    {"data in MFWR",
	     {far0,
	      wcfg,
	      FrameData({5}),
	      mfw,
	      {Reg::MFWR, std::vector<uint32_t>(8, 1)}}},
	    {"no address for a copy",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), Mfwr(4)}},
	    {"the frame is not written at its own address",
	     {far0, wcfg, FrameData({5}), mfw, far2, Mfwr(4)}},
	    {"an address without a copy",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), far1, far2, Mfwr(4)}},
	    {"the last address without a copy",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), far2, lfrm}},
	    {"the end without a copy",
	     {far0, wcfg, FrameData({0}), mfw, Mfwr(8), far2}},
	    {"FDRI after MFW",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), FrameData({6, 0})}},
	    {"FDRI without the WCFG command",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), lfrm, far1,
	      FrameData({6, 0})}},
	    {"an FDRI write without padding",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), wcfg, far1,
	      FrameData({6, 7}), wcfg, far0, FrameData({5, 0})}},
	    {"an FDRI write that goes on",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), wcfg, far1,
	      FrameData({6, 0}), FrameData({7, 0})}},
	    {"the last FDRI write without padding",
	     {far0, wcfg, FrameData({5}), mfw, Mfwr(8), wcfg, far1,
	      FrameData({6, 7}), lfrm}},
	};
	for (const auto& use : unknown) {
		SCOPED_TRACE(use.first);
		const auto config = ReadWrites<Series7>(part, use.second);
		EXPECT_EQ(config.status().code(),
		          absl::StatusCode::kUnimplemented);
	}
}

TEST(ConfigurationTest, IncompleteFramesForMfwrAreReturnedAsErrors) {
	using Reg = Series7::ConfRegType;
	const xc7series::Part part(
	    0x1234, std::vector<xc7series::FrameAddress>{0, 1, 2, 3});
	const RegisterWrite wcfg{Reg::CMD, {1}};
	const RegisterWrite mfw{Reg::CMD, {2}};
	const RegisterWrite far0{Reg::FAR, {0}};
	// An FDRI write that ends in the middle of a frame.
	auto partial = [](size_t words) {
		return RegisterWrite{Reg::FDRI,
		                     std::vector<uint32_t>(words, 5)};
	};

	const std::map<std::string, std::vector<RegisterWrite>> incomplete{
	    {"part of a frame", {far0, wcfg, partial(50), mfw, Mfwr(8)}},
	    {"a frame and part of one",
	     {far0, wcfg, partial(101 + 50), mfw, Mfwr(8)}},
	};
	for (const auto& use : incomplete) {
		SCOPED_TRACE(use.first);
		const auto config = ReadWrites<Series7>(part, use.second);
		EXPECT_EQ(config.status().code(),
		          absl::StatusCode::kUnimplemented);
	}
}

TEST(ConfigurationTest, ReadsOfMfwrAreReturnedAsErrors) {
	using Reg = Series7::ConfRegType;
	using Packet = ConfigurationPacket<Reg>;
	const xc7series::Part part(
	    0x1234, std::vector<xc7series::FrameAddress>{0, 1, 2, 3});
	// A compressed bitstream that the reader knows.
	const std::vector<RegisterWrite> writes{
	    {Reg::FAR, {0}}, {Reg::CMD, {1}}, FrameData({5}), {Reg::CMD, {2}},
	    Mfwr(8),         {Reg::FAR, {2}}, Mfwr(4)};
	std::vector<Packet> known;
	for (const auto& write : writes) {
		known.emplace_back(TYPE1, Packet::Opcode::Write, write.reg,
		                   absl::MakeConstSpan(write.words));
	}
	auto code = [&part](auto& packets) {
		return Configuration<Series7>::InitWithPackets(part, packets)
		    .status()
		    .code();
	};
	ASSERT_EQ(code(known), absl::StatusCode::kOk);

	// A NOP does nothing. A read, or the reserved opcode, is an error
	// anywhere in the bitstream and in every architecture.
	const Packet::Opcode kReserved = static_cast<Packet::Opcode>(3);
	for (const auto opcode :
	     {Packet::Opcode::NOP, Packet::Opcode::Read, kReserved}) {
		SCOPED_TRACE(opcode);
		const auto expected = opcode == Packet::Opcode::NOP
		                          ? absl::StatusCode::kOk
		                          : absl::StatusCode::kUnimplemented;
		const Packet access(TYPE1, opcode, Reg::MFWR, {});
		// Before the first MFWR write, between the two, and at the end.
		for (size_t at : {0, 5, 7}) {
			SCOPED_TRACE(at);
			auto packets = known;
			packets.insert(packets.begin() + at, access);
			EXPECT_EQ(code(packets), expected);
		}
		std::vector<Packet> alone{access};
		EXPECT_EQ(code(alone), expected);
		EXPECT_EQ(
		    Configuration<UltraScale>::InitWithPackets(part, alone)
		        .status()
		        .code(),
		    expected);
		EXPECT_EQ(
		    Configuration<UltraScalePlus>::InitWithPackets(part, alone)
		        .status()
		        .code(),
		    expected);
	}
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

// The frame that an FDRI write followed by MFW leaves for MFWR is its last
// one. Any other FDRI write ends with a frame of padding.
static std::map<uint32_t, std::vector<uint32_t>> FramesWritten(
    const Series7::ConfigurationPackage& packets,
    const xc7series::Part& part) {
	std::map<uint32_t, std::vector<uint32_t>> written;
	constexpr size_t kWords = Series7::words_per_frame;
	uint32_t address = 0;
	std::vector<uint32_t> buffer;
	for (size_t i = 0; i < packets.size(); i++) {
		const auto& packet = *packets[i];
		const auto& data = packet.data();
		if (packet.address() == Series7::ConfRegType::FAR &&
		    data.size() == 1) {
			address = data[0];
		} else if (packet.address() == Series7::ConfRegType::FDRI &&
		           !data.empty()) {
			const auto& next = *packets[i + 1];
			const bool feeds_mfwr =
			    next.address() == Series7::ConfRegType::CMD &&
			    next.data()[0] == 2;
			const size_t count = data.size() / kWords;
			xc7series::FrameAddress frame = address;
			for (size_t ii = 0; ii < count; ii++) {
				buffer.assign(data.begin() + ii * kWords,
				              data.begin() + (ii + 1) * kWords);
				const bool is_padding =
				    !feeds_mfwr && ii + 1 == count;
				if (is_padding) {
					break;
				}
				written[frame] = buffer;
				auto next_frame =
				    part.GetNextFrameAddress(frame);
				if (!next_frame) {
					break;
				}
				const bool is_new_row =
				    *next_frame >> 17 != frame >> 17;
				if (is_new_row) {
					ii += 2;
				}
				frame = *next_frame;
			}
		} else if (packet.address() == Series7::ConfRegType::MFWR &&
		           data.size() == 4) {
			written[address] = buffer;
		}
	}
	return written;
}

static std::vector<xc7series::FrameAddress> TwoRowsAndABlockRamRow(
    int frames_per_row) {
	std::vector<xc7series::FrameAddress> addresses;
	for (int row = 0; row < 3; row++) {
		const auto type = row == 2 ? xc7series::BlockType::BLOCK_RAM
		                           : xc7series::BlockType::CLB_IO_CLK;
		for (int minor = 0; minor < frames_per_row; minor++) {
			addresses.push_back(xc7series::FrameAddress(
			    type, false, row % 2, 0, minor));
		}
	}
	return addresses;
}

// Every packet from the first FAR write to the end of the frames, as Vivado
// 2026.1 writes them.
TEST(ConfigurationTest, CompressFramesCopiesEqualFramesInARow) {
	const auto addresses = TwoRowsAndABlockRamRow(6);
	auto part =
	    absl::optional<xc7series::Part>(xc7series::Part(0x1234, addresses));
	// Frame 1 has a copy, and frame 2 comes right after it but must not go
	// in the same write. The write of frame 5 goes on through row 1, which
	// repeats data of row 0 that is not a copy there, to the first frame of
	// the block RAM. The last write ends with the part.
	const uint32_t values[] = {
	    0, 1, 2, 1, 0, 3,  // row 0
	    3, 4, 5, 6, 7, 8,  // row 1
	    0, 0, 9, 0, 0, 7,  // block RAM
	};
	Frames<Series7> frames;
	for (size_t i = 0; i < addresses.size(); i++) {
		frames.getFrames()[addresses[i]] =
		    std::vector<uint32_t>(101, values[i]);
	}
	auto packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);
	Series7::ConfigurationPackage packets;
	Configuration<Series7>::createConfigurationPackage(packets, packet_data,
	                                                   part);
	Configuration<Series7>::compressFrames(packets, frames.getFrames(),
	                                       packet_data);

	// {address of the FDRI write, frames in it with the padding, copies}
	const struct {
		uint32_t address;
		size_t frames;
		std::vector<uint32_t> copies;
	} writes[] = {
	    {0x000000, 1, {0x000004}},
	    {0x000001, 1, {0x000003}},
	    {0x000002, 2, {}},
	    {0x000005, 12, {0x800001, 0x800003, 0x800004}},
	    {0x800002, 2, {}},
	    {0x800005, 3, {}},
	};
	std::vector<std::pair<Series7::ConfRegType, std::vector<uint32_t>>>
	    expected;
	using Reg = Series7::ConfRegType;
	auto nops = [&](int count) {
		expected.insert(expected.end(), count, {Reg::CRC, {}});
	};
	for (const auto& write : writes) {
		if (write.address == 0) {
			expected.push_back({Reg::FAR, {0}});
			expected.push_back({Reg::CMD, {1}});
		} else {
			expected.push_back({Reg::CMD, {1}});
			nops(1);
			expected.push_back({Reg::FAR, {write.address}});
		}
		nops(1);
		expected.push_back({Reg::FDRI, {}});
		if (write.copies.empty()) {
			continue;
		}
		const int nops_after_mfwr = write.copies[0] >= 0x800000 ? 8 : 0;
		expected.push_back({Reg::CMD, {2}});
		nops(12);
		expected.push_back({Reg::MFWR, std::vector<uint32_t>(8, 0)});
		nops(nops_after_mfwr);
		for (uint32_t copy : write.copies) {
			expected.push_back({Reg::FAR, {copy}});
			expected.push_back(
			    {Reg::MFWR, std::vector<uint32_t>(4, 0)});
			nops(nops_after_mfwr);
		}
	}
	size_t first = 0;
	while (packets[first]->address() != Reg::FAR) {
		first++;
	}
	ASSERT_GE(packets.size(), first + expected.size());
	size_t write = 0;
	for (size_t i = 0; i < expected.size(); i++) {
		const auto& packet = *packets[first + i];
		EXPECT_EQ(packet.address(), expected[i].first) << i;
		if (expected[i].first == Reg::FDRI) {
			EXPECT_EQ(packet.data().size(),
			          writes[write++].frames * 101);
		} else {
			EXPECT_EQ(packet.data(),
			          absl::MakeConstSpan(expected[i].second))
			    << i;
		}
	}

	const auto written = FramesWritten(packets, *part);
	ASSERT_EQ(written.size(), addresses.size());
	for (const auto& frame : frames.getFrames()) {
		EXPECT_EQ(written.at(frame.first), frame.second)
		    << std::hex << frame.first;
	}

	// Bit 12 of CTL1 is set in the header, before the frames, and cleared
	// right after LFRM. The package has no other CTL1 write.
	std::vector<size_t> ctl1;
	for (size_t i = 0; i < packets.size(); i++) {
		if (packets[i]->address() == Reg::CTL1) {
			ctl1.push_back(i);
		}
	}
	ASSERT_EQ(ctl1.size(), 2u);
	ASSERT_GE(ctl1[0], 1u);
	EXPECT_LT(ctl1[0], first);
	EXPECT_GE(ctl1[1] - 2, first + expected.size());
	const struct {
		size_t index;
		Reg reg;
		uint32_t value;
	} control[] = {
	    {ctl1[0] - 1, Reg::MASK, 0x1000}, {ctl1[0], Reg::CTL1, 0x1000},
	    {ctl1[1] - 2, Reg::CMD, 3},  // LFRM
	    {ctl1[1] - 1, Reg::MASK, 0x1000}, {ctl1[1], Reg::CTL1, 0},
	};
	for (const auto& write : control) {
		const auto& packet = *packets[write.index];
		EXPECT_EQ(packet.address(), write.reg) << write.index;
		EXPECT_EQ(packet.data(), absl::MakeConstSpan(&write.value, 1))
		    << write.index;
	}
}

// Without equal frames there is one write, the one of an uncompressed
// bitstream. A type 1 packet has up to 2047 words: 18 frames with the padding
// fit and 21 do not.
TEST(ConfigurationTest, CompressFramesWithoutEqualFrames) {
	for (const int frames_per_row : {4, 5}) {
		const auto addresses = TwoRowsAndABlockRamRow(frames_per_row);
		auto part = absl::optional<xc7series::Part>(
		    xc7series::Part(0x1234, addresses));
		Frames<Series7> frames;
		for (size_t i = 0; i < addresses.size(); i++) {
			frames.getFrames()[addresses[i]] =
			    std::vector<uint32_t>(101, i + 1);
		}
		auto packet_data =
		    Configuration<Series7>::createType2ConfigurationPacketData(
		        frames.getFrames(), part);
		const auto uncompressed = packet_data;
		Series7::ConfigurationPackage packets;
		Configuration<Series7>::createConfigurationPackage(
		    packets, packet_data, part);
		Configuration<Series7>::compressFrames(
		    packets, frames.getFrames(), packet_data);

		size_t fdri_writes = 0;
		for (const auto& packet : packets) {
			EXPECT_NE(packet->address(),
			          Series7::ConfRegType::MFWR);
			if (packet->address() != Series7::ConfRegType::FDRI ||
			    packet->data().empty()) {
				continue;
			}
			fdri_writes++;
			EXPECT_EQ(packet->data(),
			          absl::MakeConstSpan(uncompressed));
			EXPECT_EQ(packet->header_type(),
			          static_cast<unsigned int>(
			              frames_per_row == 4 ? TYPE1 : TYPE2));
		}
		EXPECT_EQ(fdri_writes, 1u);
	}
}

// Compressing twice is an error that leaves the package as it was, also when no
// frame is repeated and the package has no MFWR write.
TEST(ConfigurationTest, CompressFramesRejectsACompressedPackage) {
	for (const bool has_copies : {true, false}) {
		const auto addresses = TwoRowsAndABlockRamRow(4);
		auto part = absl::optional<xc7series::Part>(
		    xc7series::Part(0x1234, addresses));
		Frames<Series7> frames;
		for (size_t i = 0; i < addresses.size(); i++) {
			frames.getFrames()[addresses[i]] =
			    std::vector<uint32_t>(101, has_copies ? 0 : i + 1);
		}
		auto packet_data =
		    Configuration<Series7>::createType2ConfigurationPacketData(
		        frames.getFrames(), part);
		Series7::ConfigurationPackage packets;
		Configuration<Series7>::createConfigurationPackage(
		    packets, packet_data, part);
		Configuration<Series7>::compressFrames(
		    packets, frames.getFrames(), packet_data);
		const bool has_mfwr = std::any_of(
		    packets.begin(), packets.end(), [](const auto& packet) {
			    return packet->address() ==
			           Series7::ConfRegType::MFWR;
		    });
		EXPECT_EQ(has_mfwr, has_copies);

		const auto compressed = packets;
		const auto compressed_data = packet_data;
		EXPECT_THROW(Configuration<Series7>::compressFrames(
		                 packets, frames.getFrames(), packet_data),
		             std::invalid_argument);
		EXPECT_EQ(packets, compressed);
		EXPECT_EQ(packet_data, compressed_data);
	}
}

static uint32_t ComputeExpectedCrc(
    const Series7::ConfigurationPackage& packets,
    uint32_t* out_crc_packet_val,
    size_t* out_crc_packet_count) {
	using Reg = Series7::ConfRegType;
	using Packet = ConfigurationPacket<Reg>;
	uint32_t crc = 0;
	uint32_t checked_crc = 0;
	auto last_reg = Reg::CRC;
	*out_crc_packet_count = 0;
	*out_crc_packet_val = 0;
	for (const auto& packet : packets) {
		if (packet->opcode() != Packet::Opcode::Write) {
			continue;
		}
		if (packet->header_type() == TYPE1) {
			last_reg = packet->address();
		}
		const Reg reg = last_reg;
		if (reg == Reg::CMD && packet->data().size() == 1 &&
		    packet->data()[0] ==
		        static_cast<uint32_t>(xc7series::Command::RCRC)) {
			crc = 0;
			continue;
		}
		if (reg == Reg::CRC && packet->data().size() == 1) {
			*out_crc_packet_val = packet->data()[0];
			checked_crc = crc;
			++(*out_crc_packet_count);
			continue;
		}
		for (uint32_t word : packet->data()) {
			crc = xc7series::icap_crc(static_cast<uint32_t>(reg),
			                          word, crc);
		}
	}
	return checked_crc;
}

TEST(ConfigurationTest, SetEnableFallbackTogglesCtl0Bit10) {
	const auto addresses = TwoRowsAndABlockRamRow(2);
	auto part =
	    absl::optional<xc7series::Part>(xc7series::Part(0x1234, addresses));
	Frames<Series7> frames;
	for (const auto& addr : addresses) {
		frames.getFrames()[addr] = std::vector<uint32_t>(101, 0);
	}
	auto packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);
	Series7::ConfigurationPackage packets;
	Configuration<Series7>::createConfigurationPackage(packets, packet_data,
	                                                   part);

	Configuration<Series7>::setEnableFallback(packets, true);
	size_t ctl0_count = 0;
	for (const auto& packet : packets) {
		if (packet->address() == Series7::ConfRegType::CTL0 &&
		    packet->data().size() == 1) {
			EXPECT_EQ(packet->data()[0], 0x101u);
			++ctl0_count;
		}
	}
	EXPECT_EQ(ctl0_count, 2u);

	Configuration<Series7>::setEnableFallback(packets, false);
	for (const auto& packet : packets) {
		if (packet->address() == Series7::ConfRegType::CTL0 &&
		    packet->data().size() == 1) {
			EXPECT_EQ(packet->data()[0], 0x501u);
		}
	}
}

TEST(ConfigurationTest, SetWatchdogTimerAndWarmBootStartAddress) {
	const auto addresses = TwoRowsAndABlockRamRow(2);
	auto part =
	    absl::optional<xc7series::Part>(xc7series::Part(0x1234, addresses));
	Frames<Series7> frames;
	for (const auto& addr : addresses) {
		frames.getFrames()[addr] = std::vector<uint32_t>(101, 0);
	}
	auto packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);
	Series7::ConfigurationPackage packets;
	Configuration<Series7>::createConfigurationPackage(packets, packet_data,
	                                                   part);

	constexpr uint32_t kTimerCfgMon = 0x40280000u;
	constexpr uint32_t kWbstarAddr = 0x00BE0000u;
	Configuration<Series7>::setWatchdogTimer(packets, kTimerCfgMon);
	Configuration<Series7>::setWarmBootStartAddress(packets, kWbstarAddr);

	size_t timer_hits = 0;
	size_t wbstar_hits = 0;
	size_t iprog_hits = 0;
	for (size_t i = 0; i < packets.size(); ++i) {
		const auto& packet = packets[i];
		if (packet->address() == Series7::ConfRegType::TIMER &&
		    packet->data().size() == 1) {
			EXPECT_EQ(packet->data()[0], kTimerCfgMon);
			++timer_hits;
		}
		if (packet->address() == Series7::ConfRegType::WBSTAR &&
		    packet->data().size() == 1) {
			EXPECT_EQ(packet->data()[0], kWbstarAddr);
			++wbstar_hits;
			ASSERT_LT(i + 1, packets.size());
			const auto& next = packets[i + 1];
			EXPECT_EQ(
			    next->opcode(),
			    ConfigurationPacket<Series7::ConfRegType>::Opcode::
			        Write);
			EXPECT_EQ(next->address(), Series7::ConfRegType::CMD);
			ASSERT_EQ(next->data().size(), 1u);
			EXPECT_EQ(next->data()[0],
			          static_cast<uint32_t>(
			              xc7series::Command::IPROG));
			++iprog_hits;
		}
	}
	EXPECT_EQ(timer_hits, 1u);
	EXPECT_EQ(wbstar_hits, 1u);
	EXPECT_EQ(iprog_hits, 1u);
}

TEST(ConfigurationTest, SetWarmBootStartAddressSupportsNoIprogAtomicErrorAndCrc) {
	using Reg = Series7::ConfRegType;

	const auto addresses = TwoRowsAndABlockRamRow(2);
	auto part =
	    absl::optional<xc7series::Part>(xc7series::Part(0x1234, addresses));
	Frames<Series7> frames;
	for (size_t i = 0; i < addresses.size(); ++i) {
		frames.getFrames()[addresses[i]] =
		    std::vector<uint32_t>(101, 0x00110000u + i);
	}
	auto packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);

	// 1. trigger_iprog = false leaves the following CMD write as NOP.
	{
		Series7::ConfigurationPackage packets;
		Configuration<Series7>::createConfigurationPackage(
		    packets, packet_data, part);
		Configuration<Series7>::setWarmBootStartAddress(
		    packets, 0x00BE0000u, false);
		bool saw_wbstar = false;
		for (size_t i = 0; i < packets.size(); ++i) {
			if (packets[i]->address() == Reg::WBSTAR &&
			    packets[i]->data().size() == 1) {
				saw_wbstar = true;
				EXPECT_EQ(packets[i]->data()[0], 0x00BE0000u);
				ASSERT_LT(i + 1, packets.size());
				EXPECT_EQ(packets[i + 1]->address(), Reg::CMD);
				ASSERT_EQ(packets[i + 1]->data().size(), 1u);
				EXPECT_EQ(
				    packets[i + 1]->data()[0],
				    static_cast<uint32_t>(
				        xc7series::Command::NOP));
			}
		}
		EXPECT_TRUE(saw_wbstar);
	}

	// 2. Missing CMD NULL after WBSTAR throws and leaves WBSTAR unchanged.
	{
		Series7::ConfigurationPackage packets;
		Configuration<Series7>::createConfigurationPackage(
		    packets, packet_data, part);
		size_t wbstar_idx = packets.size();
		for (size_t i = 0; i < packets.size(); ++i) {
			if (packets[i]->address() == Reg::WBSTAR &&
			    packets[i]->data().size() == 1) {
				wbstar_idx = i;
				break;
			}
		}
		ASSERT_LT(wbstar_idx + 1, packets.size());
		packets.erase(packets.begin() + wbstar_idx + 1);
		EXPECT_THROW(
		    Configuration<Series7>::setWarmBootStartAddress(
		        packets, 0x00BE0000u, true),
		    std::invalid_argument);
		EXPECT_EQ(packets[wbstar_idx]->data()[0], 0x0u);
	}

	// 3. WBSTAR + IPROG followed by enableCrc emits a matching CRC32C.
	{
		Series7::ConfigurationPackage packets;
		Configuration<Series7>::createConfigurationPackage(
		    packets, packet_data, part);
		Configuration<Series7>::setWarmBootStartAddress(
		    packets, 0x00BE0000u, true);
		Configuration<Series7>::enableCrc(packets);
		uint32_t crc_pkt_val = 0;
		size_t crc_pkt_cnt = 0;
		const uint32_t expected_crc =
		    ComputeExpectedCrc(packets, &crc_pkt_val, &crc_pkt_cnt);
		EXPECT_EQ(crc_pkt_cnt, 1u);
		EXPECT_EQ(crc_pkt_val, expected_crc);
	}
}

TEST(ConfigurationTest, EnableCrcComputesHardwareCrc32c) {
	const auto addresses = TwoRowsAndABlockRamRow(2);
	auto part =
	    absl::optional<xc7series::Part>(xc7series::Part(0x1234, addresses));
	Frames<Series7> frames;
	for (size_t i = 0; i < addresses.size(); ++i) {
		frames.getFrames()[addresses[i]] =
		    std::vector<uint32_t>(101, 0x12340000u + i);
	}
	auto packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);
	Series7::ConfigurationPackage packets;
	Configuration<Series7>::createConfigurationPackage(packets, packet_data,
	                                                   part);
	Configuration<Series7>::enableCrc(packets);

	uint32_t crc_pkt_val = 0;
	size_t crc_pkt_cnt = 0;
	const uint32_t expected_crc =
	    ComputeExpectedCrc(packets, &crc_pkt_val, &crc_pkt_cnt);
	EXPECT_EQ(crc_pkt_cnt, 1u);
	EXPECT_EQ(crc_pkt_val, expected_crc);
	EXPECT_NE(crc_pkt_val, 0u);

	// Enabling CRC twice must be rejected.
	EXPECT_THROW(Configuration<Series7>::enableCrc(packets),
	             std::invalid_argument);

	// Flipping a single frame bit must change the computed CRC.
	frames.getFrames()[addresses[0]][0] ^= 1u;
	auto packet_data_flipped =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);
	Series7::ConfigurationPackage packets_flipped;
	Configuration<Series7>::createConfigurationPackage(
	    packets_flipped, packet_data_flipped, part);
	Configuration<Series7>::enableCrc(packets_flipped);

	uint32_t crc_flipped_val = 0;
	size_t crc_flipped_cnt = 0;
	const uint32_t expected_flipped = ComputeExpectedCrc(
	    packets_flipped, &crc_flipped_val, &crc_flipped_cnt);
	EXPECT_EQ(crc_flipped_cnt, 1u);
	EXPECT_EQ(crc_flipped_val, expected_flipped);
	EXPECT_NE(crc_flipped_val, crc_pkt_val);
}

TEST(ConfigurationTest, EnableCrcWorksWithFallbackTimerAndCompress) {
	const auto addresses = TwoRowsAndABlockRamRow(4);
	auto part =
	    absl::optional<xc7series::Part>(xc7series::Part(0x1234, addresses));
	Frames<Series7> frames;
	for (size_t i = 0; i < addresses.size(); ++i) {
		frames.getFrames()[addresses[i]] =
		    std::vector<uint32_t>(101, (i % 2 == 0) ? 0xA5A5A5A5u : i);
	}
	auto packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);
	Series7::ConfigurationPackage packets;
	Configuration<Series7>::createConfigurationPackage(packets, packet_data,
	                                                   part);
	Configuration<Series7>::setConfigRate(packets, 33);
	Configuration<Series7>::compressFrames(packets, frames.getFrames(),
	                                       packet_data);
	Configuration<Series7>::setMatchCycle(packets, 7);
	Configuration<Series7>::setEnableFallback(packets, true);
	Configuration<Series7>::setWatchdogTimer(packets, 0x40280000u);
	Configuration<Series7>::setWarmBootStartAddress(packets, 0x00BE0000u);
	Configuration<Series7>::enableCrc(packets);

	uint32_t crc_pkt_val = 0;
	size_t crc_pkt_cnt = 0;
	const uint32_t expected_crc =
	    ComputeExpectedCrc(packets, &crc_pkt_val, &crc_pkt_cnt);
	EXPECT_EQ(crc_pkt_cnt, 1u);
	EXPECT_EQ(crc_pkt_val, expected_crc);
}

TEST(ConfigurationTest, EnableCrcLeavesPackageUnchangedOnExistingLaterCrc) {
	using Reg = Series7::ConfRegType;
	using Packet = ConfigurationPacket<Reg>;
	const auto addresses = TwoRowsAndABlockRamRow(2);
	auto part =
	    absl::optional<xc7series::Part>(xc7series::Part(0x1234, addresses));
	Frames<Series7> frames;
	for (const auto& addr : addresses) {
		frames.getFrames()[addr] = std::vector<uint32_t>(101, 0x11);
	}
	auto packet_data =
	    Configuration<Series7>::createType2ConfigurationPacketData(
	        frames.getFrames(), part);
	Series7::ConfigurationPackage packets;
	Configuration<Series7>::createConfigurationPackage(packets, packet_data,
	                                                   part);
	// Append an existing CRC write after the post-FDRI RCRC.
	packets.emplace_back(new ConfigurationPacketWithPayload<1, Reg>(
	    Packet::Opcode::Write, Reg::CRC, {0xDEADBEEFu}));

	const auto original = packets;
	EXPECT_THROW(Configuration<Series7>::enableCrc(packets),
	             std::invalid_argument);
	EXPECT_EQ(packets, original);
}

TEST(ConfigurationTest, EnableCrcMatchesVivadoBitstreamFixture) {
	using Reg = Series7::ConfRegType;
	using Packet = ConfigurationPacket<Reg>;

	auto bitstream =
	    prjxray::MemoryMappedFile::InitWithFile("configuration_test.bit");
	ASSERT_TRUE(bitstream);
	auto reader =
	    BitstreamReader<Series7>::InitWithBytes(bitstream->as_bytes());
	ASSERT_TRUE(reader);

	// Convert Vivado's CRC writes to RCRC commands, record Vivado's
	// golden post-FDRI CRC32C value (0x4E23C07C), and verify enableCrc()
	// reproduces it bit-for-bit without consulting icap_crc in the test.
	Series7::ConfigurationPackage packets;
	std::deque<std::vector<uint32_t>> owned_data;
	absl::optional<uint32_t> vivado_post_fdri_crc;
	bool seen_fdri = false;
	for (const auto& pkt : *reader) {
		if (pkt.opcode() == Packet::Opcode::Write &&
		    pkt.address() == Reg::FDRI && !pkt.data().empty()) {
			seen_fdri = true;
		}
		if (pkt.opcode() == Packet::Opcode::Write &&
		    pkt.address() == Reg::CRC && pkt.data().size() == 1) {
			if (seen_fdri && !vivado_post_fdri_crc.has_value()) {
				vivado_post_fdri_crc = pkt.data()[0];
			}
			packets.emplace_back(
			    new ConfigurationPacketWithPayload<1, Reg>(
			        Packet::Opcode::Write, Reg::CMD,
			        {static_cast<uint32_t>(
			            xc7series::Command::RCRC)}));
			continue;
		}
		owned_data.emplace_back(pkt.data().begin(), pkt.data().end());
		packets.emplace_back(
		    new Packet(pkt.header_type(), pkt.opcode(), pkt.address(),
		               absl::MakeConstSpan(owned_data.back())));
	}
	ASSERT_TRUE(vivado_post_fdri_crc.has_value());
	EXPECT_EQ(*vivado_post_fdri_crc, 0x4E23C07Cu);

	Configuration<Series7>::enableCrc(packets);

	size_t crc_count = 0;
	uint32_t emitted_crc = 0;
	for (const auto& pkt : packets) {
		if (pkt->opcode() == Packet::Opcode::Write &&
		    pkt->address() == Reg::CRC && pkt->data().size() == 1) {
			emitted_crc = pkt->data()[0];
			++crc_count;
		}
	}
	EXPECT_EQ(crc_count, 1u);
	EXPECT_EQ(emitted_crc, 0x4E23C07Cu);
}
