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
#include <fstream>
#include <iostream>
#include <stdexcept>

#include <absl/strings/str_cat.h>
#include <absl/strings/str_split.h>
#include <absl/time/clock.h>
#include <absl/time/time.h>

#include <prjxray/xilinx/architectures.h>
#include <prjxray/xilinx/bitstream_writer.h>
#include <prjxray/xilinx/configuration.h>
#include <prjxray/xilinx/configuration_packet_with_payload.h>
#include <prjxray/xilinx/nop_packet.h>
#include <prjxray/xilinx/spartan6/command.h>
#include <prjxray/xilinx/xc7series/command.h>
#include <prjxray/xilinx/xc7series/configuration_options_0_value.h>
#include <prjxray/xilinx/xc7series/crc.h>

namespace prjxray {
namespace xilinx {

template <>
Configuration<Spartan6>::PacketData
Configuration<Spartan6>::createType2ConfigurationPacketData(
    const Frames<Spartan6>::Frames2Data& frames,
    absl::optional<Spartan6::Part>& part) {
	// Generate a single type 2 packet that writes everything at once.
	PacketData packet_data;
	for (auto& frame : frames) {
		std::copy(frame.second.begin(), frame.second.end(),
		          std::back_inserter(packet_data));
	}

	// Insert payload length
	size_t packet_data_size = packet_data.size() - 2;
	packet_data.insert(packet_data.begin(), packet_data_size & 0xFFFF);
	packet_data.insert(packet_data.begin(),
	                   (packet_data_size >> 16) & 0xFFFF);
	return packet_data;
}

template <>
void Configuration<Spartan6>::createConfigurationPackage(
    Spartan6::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<Spartan6::Part>& part) {
	using ArchType = Spartan6;
	using ConfigurationRegister = ArchType::ConfRegType;
	// Initialization sequence
	//
	// Reset CRC
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(spartan6::Command::RCRC)}));

	// NOP
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());

	// Frame length
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FLR, {0x0380}));

	// Configuration Options 1
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::COR1, {0x3d08}));

	// Configurations Options2
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::COR2, {0x9ee}));

	// IDCODE
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<2, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::IDCODE,
	        {part->idcode() >> 16, part->idcode()}));

	// Control MASK
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0xcf}));

	// Control options
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL, {0x81}));

	// NOP packets
	for (int i = 0; i < 17; i++) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}

	// CCLK FREQ
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CCLK_FREQ, {0x3cc8}));

	// PWRDN_REG
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::PWRDN_REG, {0x881}));

	// EYE MASK
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::EYE_MASK, {0x0}));

	// House Clean Option
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::HC_OPT_REG, {0x1f}));

	// Configuration Watchdog Timer
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CWDT, {0xffff}));

	// GWE cycle during wake-up from suspend
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::PU_GWE, {0x5}));

	// GTS cycle during wake-up from suspend
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::PU_GTS, {0x4}));

	// Reboot mode
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MODE_REG, {0x100}));

	// General options 1
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::GENERAL1, {0x0}));

	// General options 2
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::GENERAL2, {0x0}));

	// General options 3
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::GENERAL3, {0x0}));

	// General options 4
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::GENERAL4, {0x0}));

	// General options 5
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::GENERAL5, {0x0}));

	// SEU frequency, enable and status
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::SEU_OPT, {0x1be2}));

	// Expected readback signature for SEU detection
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<2, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::EXP_SIGN, {0x0, 0x0}));

	// NOP
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());

	// FAR
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<2, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR_MAJ, {0x0, 0x0}));

	// Write Configuration Data
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(spartan6::Command::WCFG)}));

	// Frame data write
	out_packets.emplace_back(new ConfigurationPacket<ConfigurationRegister>(
	    TYPE2, ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::FDRI, {packet_data}));

	// NOP packets
	for (int i = 0; i < 24; i++) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}

	// Finalization sequence
	//
	// Set/reset the IOB and CLB flip-flops
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(spartan6::Command::GRESTORE)}));

	// Last Frame
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(spartan6::Command::LFRM)}));

	// NOP packets
	for (int i = 0; i < 4; i++) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}

	// Set/reset the IOB and CLB flip-flops
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(spartan6::Command::GRESTORE)}));

	// Startup sequence
	//
	// Start
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(spartan6::Command::START)}));

	// Control MASK
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0xff}));

	// Control options
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL, {0x81}));

	// CRC
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<2, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CRC, {0x39, 0xe423}));

	// Desync
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(spartan6::Command::DESYNC)}));

	// NOP packets
	for (int i = 0; i < 14; i++) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}
}

template <>
bool Configuration<Series7>::usesDci(
    const Frames<Series7>::Frames2Data& frames) {
	// CFG_CENTER_MID.DCI_IN_USE: Vivado sets these bits when any I/O bank
	// uses DCI. The column of CFG_CENTER_MID depends on the device, but it
	// is always in bottom row 0 and has 30 frames. The few other columns
	// of that size have no known bits at these positions.
	constexpr uint32_t kFirstMinor = 26;
	constexpr size_t kWord = 67;
	constexpr uint32_t kBits = 0x7 << 23;
	for (auto& frame : frames) {
		const xc7series::FrameAddress& address = frame.first;
		const bool is_first_minor =
		    address.block_type() == xc7series::BlockType::CLB_IO_CLK &&
		    address.is_bottom_half_rows() && address.row() == 0 &&
		    address.minor() == kFirstMinor;
		if (!is_first_minor) {
			continue;
		}
		const bool has_30_frames =
		    frames.count(address + 29 - kFirstMinor) &&
		    !frames.count(address + 30 - kFirstMinor);
		if (!has_30_frames) {
			continue;
		}
		const bool dci_in_use =
		    (frame.second.at(kWord) & kBits) == kBits &&
		    (frames.at(address + 1).at(kWord) & kBits) == kBits;
		if (dci_in_use) {
			return true;
		}
	}
	return false;
}

template <>
void Configuration<Series7>::setMatchCycle(
    Series7::ConfigurationPackage& out_packets,
    uint32_t match_cycle) {
	using ConfigurationRegister = Series7::ConfRegType;
	for (auto& packet : out_packets) {
		const bool is_cor0_write =
		    packet->opcode() ==
		        ConfigurationPacket<
		            ConfigurationRegister>::Opcode::Write &&
		    packet->address() == ConfigurationRegister::COR0 &&
		    packet->data().size() == 1;
		if (is_cor0_write) {
			const uint32_t cor0 = bit_field_set<uint32_t>(
			    packet->data()[0], 11, 9, match_cycle);
			packet.reset(new ConfigurationPacketWithPayload<
			             1, ConfigurationRegister>(
			    ConfigurationPacket<
			        ConfigurationRegister>::Opcode::Write,
			    ConfigurationRegister::COR0, {cor0}));
		}
	}
}

template <>
void Configuration<Series7>::createConfigurationPackage(
    Series7::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<Series7::Part>& part) {
	using ArchType = Series7;
	using ConfigurationRegister = ArchType::ConfRegType;
	// Initialization sequence
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::TIMER, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::WBSTAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::NOP)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::UNKNOWN, {0x0}));

	// Configuration Options 0
	out_packets.emplace_back(new ConfigurationPacketWithPayload<
	                         1, ConfigurationRegister>(
	    ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::COR0,
	    {xc7series::ConfigurationOptions0Value()
	         .SetAddPipelineStageForDoneIn(true)
	         .SetReleaseDonePinAtStartupCycle(
	             xc7series::ConfigurationOptions0Value::SignalReleaseCycle::
	                 Phase4)
	         .SetStallAtStartupCycleUntilDciMatch(
	             xc7series::ConfigurationOptions0Value::StallCycle::NoWait)
	         .SetStallAtStartupCycleUntilMmcmLock(
	             xc7series::ConfigurationOptions0Value::StallCycle::NoWait)
	         .SetReleaseGtsSignalAtStartupCycle(
	             xc7series::ConfigurationOptions0Value::SignalReleaseCycle::
	                 Phase5)
	         .SetReleaseGweSignalAtStartupCycle(
	             xc7series::ConfigurationOptions0Value::SignalReleaseCycle::
	                 Phase6)}));

	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::COR1, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::IDCODE, {part->idcode()}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::SWITCH)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x401}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL0, {0x501}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL1, {0x0}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::WCFG)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());

	// Frame data write
	out_packets.emplace_back(new ConfigurationPacket<ConfigurationRegister>(
	    TYPE1, ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::FDRI, {}));
	out_packets.emplace_back(new ConfigurationPacket<ConfigurationRegister>(
	    TYPE2, ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::FDRI, packet_data));

	// Finalization sequence
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::GRESTORE)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::LFRM)}));
	for (int ii = 0; ii < 100; ++ii) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::START)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x3be0000}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x501}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL0, {0x501}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::DESYNC)}));
	for (int ii = 0; ii < 400; ++ii) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}
}

template <>
void Configuration<Series7>::addSpiReadOptions(
    Series7::ConfigurationPackage& out_packets,
    int bus_width,
    bool address_32bit) {
	using ConfigurationRegister = Series7::ConfRegType;
	// BSPI: bits [9:8] are the bus width, the low byte is the read
	// opcode the device sends to the flash. These are the values Vivado
	// writes: fast read 0x0B, dual output 0x3B and quad output 0x6B, and
	// their 4-byte-address forms 0x0C, 0x3C and 0x6C.
	uint32_t width_field;
	uint32_t opcode;
	switch (bus_width) {
		case 1:
			width_field = 0;
			opcode = 0x0B;
			break;
		case 2:
			width_field = 1;
			opcode = 0x3B;
			break;
		case 4:
			width_field = 2;
			opcode = 0x6B;
			break;
		default:
			throw std::invalid_argument(
			    "SPI bus width must be 1, 2 or 4");
	}
	if (address_32bit) {
		opcode += 1;
	}
	const uint32_t bspi = (width_field << 8) | opcode;

	// Vivado writes these right after the first NOP that follows the
	// sync word, which is the first packet createConfigurationPackage
	// adds.
	Series7::ConfigurationPackage spi_packets;
	spi_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::BSPI, {bspi}));
	spi_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::BSPI_READ)}));
	spi_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	auto position =
	    out_packets.empty() ? out_packets.end() : out_packets.begin() + 1;
	out_packets.insert(position, spi_packets.begin(), spi_packets.end());
}

template <>
void Configuration<Series7>::setConfigRate(
    Series7::ConfigurationPackage& out_packets,
    int mhz) {
	using ConfigurationRegister = Series7::ConfRegType;
	// COR0[22:17] (OSCFSEL) for each BITSTREAM.CONFIG.CONFIGRATE value,
	// as Vivado 2025.2 writes it. The codes are not monotonic in the
	// rate, so they are listed rather than computed.
	static const std::map<int, uint32_t> kOscfsel{
	    {3, 0x00},  {6, 0x10},  {9, 0x01},  {12, 0x20},
	    {16, 0x11}, {22, 0x04}, {26, 0x12}, {33, 0x21},
	    {40, 0x0B}, {50, 0x15}, {66, 0x18},
	};
	auto oscfsel = kOscfsel.find(mhz);
	if (oscfsel == kOscfsel.end()) {
		throw std::invalid_argument(
		    "configuration rate must be one of 3, 6, 9, 12, 16, 22, "
		    "26, 33, 40, 50 or 66 MHz");
	}
	for (auto& packet : out_packets) {
		if (packet->opcode() ==
		        ConfigurationPacket<
		            ConfigurationRegister>::Opcode::Write &&
		    packet->address() == ConfigurationRegister::COR0 &&
		    packet->data().size() == 1) {
			const uint32_t cor0 = bit_field_set<uint32_t>(
			    packet->data()[0], 22, 17, oscfsel->second);
			packet.reset(new ConfigurationPacketWithPayload<
			             1, ConfigurationRegister>(
			    ConfigurationPacket<
			        ConfigurationRegister>::Opcode::Write,
			    ConfigurationRegister::COR0, {cor0}));
			return;
		}
	}
	throw std::invalid_argument("configuration package has no COR0 write");
}

template <>
void Configuration<Series7>::compressFrames(
    Series7::ConfigurationPackage& out_packets,
    const Frames<Series7>::Frames2Data& frames,
    PacketData& packet_data) {
	using ArchType = Series7;
	using ConfigurationRegister = ArchType::ConfRegType;
	using Packet = ConfigurationPacket<ConfigurationRegister>;
	using FrameAddress = ArchType::FrameAddress;

	// Vivado sets bit 12 of CTL1, which UG470 does not document, before
	// the frames of a compressed bitstream, and clears it after LFRM.
	constexpr uint32_t kCtl1Compressed = 1 << 12;

	// A second call would leave packets of the first one behind. Not every
	// compressed package has MFWR writes, but they all set this bit.
	const bool is_compressed = std::any_of(
	    out_packets.begin(), out_packets.end(),
	    [](const std::shared_ptr<Packet>& packet) {
		    return packet->opcode() == Packet::Opcode::Write &&
		           packet->address() == ConfigurationRegister::CTL1 &&
		           packet->data().size() == 1 &&
		           (packet->data()[0] & kCtl1Compressed) != 0;
	    });
	if (is_compressed) {
		throw std::invalid_argument(
		    "configuration package is already compressed");
	}

	// Frames with the same data in the same row (block type, half and
	// row), in address order.
	auto row_of = [](const FrameAddress& address) {
		return static_cast<uint32_t>(address) >> 17;
	};
	std::map<std::pair<uint32_t, absl::Span<const uint32_t>>,
	         std::vector<FrameAddress>>
	    same_data;
	for (auto& frame : frames) {
		same_data[{row_of(frame.first), frame.second}].push_back(
		    frame.first);
	}

	// Frames at consecutive addresses go in one FDRI write, with the same
	// two frames of padding between rows and after the last frame as in
	// createType2ConfigurationPacketData. A frame with copies ends the
	// write and stays in the frame buffer for MFWR. If the write ends
	// because the next frame is a copy, a frame of padding pushes its last
	// frame out of the buffer.
	struct FrameWrite {
		FrameAddress address;
		FrameAddress last_address;
		size_t begin;
		size_t end;
		std::vector<FrameAddress> copies;
	};
	std::vector<FrameWrite> writes;
	bool is_open = false;
	auto add_padding = [&](size_t count) {
		packet_data.resize(
		    packet_data.size() + count * ArchType::words_per_frame, 0);
	};
	auto close_write = [&]() {
		writes.back().end = packet_data.size();
		is_open = false;
	};
	packet_data.clear();
	for (auto& frame : frames) {
		const std::vector<FrameAddress>& same =
		    same_data.at({row_of(frame.first), frame.second});
		const bool is_copy = same.front() != frame.first;
		if (is_copy) {
			if (is_open) {
				add_padding(1);
				close_write();
			}
			continue;
		}
		if (!is_open) {
			writes.push_back({frame.first,
			                  frame.first,
			                  packet_data.size(),
			                  0,
			                  {}});
			is_open = true;
		}
		const bool is_new_row =
		    row_of(writes.back().last_address) != row_of(frame.first);
		if (is_new_row) {
			add_padding(2);
		}
		packet_data.insert(packet_data.end(), frame.second.begin(),
		                   frame.second.end());
		writes.back().last_address = frame.first;
		const bool has_copies = same.size() > 1;
		if (has_copies) {
			writes.back().copies.assign(same.begin() + 1,
			                            same.end());
			close_write();
		}
	}
	if (is_open) {
		add_padding(2);
		close_write();
	}

	// The packets. The NOPs are the ones Vivado writes.
	Series7::ConfigurationPackage frame_packets;
	auto add_write = [&](ConfigurationRegister reg, uint32_t value) {
		frame_packets.emplace_back(
		    new ConfigurationPacketWithPayload<1,
		                                       ConfigurationRegister>(
		        Packet::Opcode::Write, reg, {value}));
	};
	auto add_command = [&](xc7series::Command command) {
		add_write(ConfigurationRegister::CMD,
		          static_cast<uint32_t>(command));
	};
	auto add_nops = [&](int count) {
		for (int ii = 0; ii < count; ++ii) {
			frame_packets.emplace_back(
			    new NopPacket<ConfigurationRegister>());
		}
	};
	constexpr size_t kMaxType1Words = 0x7FF;
	for (auto& write : writes) {
		// createConfigurationPackage already has the address and the
		// command of the first one.
		const bool is_first = &write == &writes.front();
		if (!is_first) {
			add_command(xc7series::Command::WCFG);
			add_nops(1);
			add_write(ConfigurationRegister::FAR, write.address);
			add_nops(1);
		}
		const auto data =
		    absl::MakeConstSpan(packet_data)
		        .subspan(write.begin, write.end - write.begin);
		const bool needs_type2 = data.size() > kMaxType1Words;
		if (needs_type2) {
			frame_packets.emplace_back(
			    new Packet(TYPE1, Packet::Opcode::Write,
			               ConfigurationRegister::FDRI, {}));
		}
		frame_packets.emplace_back(new Packet(
		    needs_type2 ? TYPE2 : TYPE1, Packet::Opcode::Write,
		    ConfigurationRegister::FDRI, data));
		if (write.copies.empty()) {
			continue;
		}
		const int nops_after_mfwr =
		    write.last_address.block_type() ==
		            xc7series::BlockType::BLOCK_RAM
		        ? 8
		        : 0;
		add_command(xc7series::Command::MFW);
		add_nops(12);
		frame_packets.emplace_back(new ConfigurationPacketWithPayload<
		                           8, ConfigurationRegister>(
		    Packet::Opcode::Write, ConfigurationRegister::MFWR, {}));
		add_nops(nops_after_mfwr);
		for (auto& address : write.copies) {
			add_write(ConfigurationRegister::FAR, address);
			frame_packets.emplace_back(
			    new ConfigurationPacketWithPayload<
			        4, ConfigurationRegister>(
			        Packet::Opcode::Write,
			        ConfigurationRegister::MFWR, {}));
			add_nops(nops_after_mfwr);
		}
	}

	auto find_write = [&](ConfigurationRegister reg) {
		auto found = std::find_if(
		    out_packets.begin(), out_packets.end(),
		    [&](const std::shared_ptr<Packet>& packet) {
			    return packet->opcode() == Packet::Opcode::Write &&
			           packet->address() == reg;
		    });
		if (found == out_packets.end()) {
			throw std::invalid_argument(
			    "not a package of createConfigurationPackage");
		}
		return found;
	};

	// The empty type 1 and the type 2 write of all the frames.
	auto fdri = find_write(ConfigurationRegister::FDRI);
	fdri = out_packets.erase(fdri, fdri + 2);
	out_packets.insert(fdri, frame_packets.begin(), frame_packets.end());

	// The header already has a MASK and a CTL1 write: replace both.
	frame_packets.clear();
	add_write(ConfigurationRegister::MASK, kCtl1Compressed);
	add_write(ConfigurationRegister::CTL1, kCtl1Compressed);
	auto ctl1 = find_write(ConfigurationRegister::CTL1);
	std::copy(frame_packets.begin(), frame_packets.end(), ctl1 - 1);

	frame_packets.clear();
	add_write(ConfigurationRegister::MASK, kCtl1Compressed);
	add_write(ConfigurationRegister::CTL1, 0);
	auto lfrm = std::find_if(
	    out_packets.begin(), out_packets.end(),
	    [](const std::shared_ptr<Packet>& packet) {
		    return packet->address() == ConfigurationRegister::CMD &&
		           packet->data().size() == 1 &&
		           packet->data()[0] ==
		               static_cast<uint32_t>(xc7series::Command::LFRM);
	    });
	out_packets.insert(lfrm + 1, frame_packets.begin(),
	                   frame_packets.end());
}

template <>
void Configuration<Series7>::setEnableFallback(
    Series7::ConfigurationPackage& out_packets,
    bool enable) {
	using ConfigurationRegister = Series7::ConfRegType;
	using Packet = ConfigurationPacket<ConfigurationRegister>;
	// UG470 Table 5-25: CTL0 bit 10 (ConfigFallback) is 0 when fallback is
	// enabled and 1 when disabled.
	constexpr uint32_t kConfigFallbackDisableBit = 1u << 10;
	size_t updated = 0;
	for (auto& packet : out_packets) {
		if (packet->opcode() == Packet::Opcode::Write &&
		    packet->address() == ConfigurationRegister::CTL0 &&
		    packet->data().size() == 1) {
			uint32_t ctl0 = packet->data()[0];
			if (enable) {
				ctl0 &= ~kConfigFallbackDisableBit;
			} else {
				ctl0 |= kConfigFallbackDisableBit;
			}
			packet.reset(new ConfigurationPacketWithPayload<
			             1, ConfigurationRegister>(
			    Packet::Opcode::Write, ConfigurationRegister::CTL0,
			    {ctl0}));
			++updated;
		}
	}
	if (updated == 0) {
		throw std::invalid_argument(
		    "configuration package has no CTL0 write");
	}
}

template <>
void Configuration<Series7>::setWatchdogTimer(
    Series7::ConfigurationPackage& out_packets,
    uint32_t timer_value) {
	using ConfigurationRegister = Series7::ConfRegType;
	using Packet = ConfigurationPacket<ConfigurationRegister>;
	for (auto& packet : out_packets) {
		if (packet->opcode() == Packet::Opcode::Write &&
		    packet->address() == ConfigurationRegister::TIMER &&
		    packet->data().size() == 1) {
			packet.reset(new ConfigurationPacketWithPayload<
			             1, ConfigurationRegister>(
			    Packet::Opcode::Write, ConfigurationRegister::TIMER,
			    {timer_value}));
			return;
		}
	}
	throw std::invalid_argument("configuration package has no TIMER write");
}

template <>
void Configuration<Series7>::setWarmBootStartAddress(
    Series7::ConfigurationPackage& out_packets,
    uint32_t wbstar,
    bool trigger_iprog) {
	using ConfigurationRegister = Series7::ConfRegType;
	using Packet = ConfigurationPacket<ConfigurationRegister>;
	for (size_t i = 0; i < out_packets.size(); ++i) {
		auto& packet = out_packets[i];
		if (packet->opcode() != Packet::Opcode::Write ||
		    packet->address() != ConfigurationRegister::WBSTAR ||
		    packet->data().size() != 1) {
			continue;
		}
		if (trigger_iprog) {
			bool has_cmd_after = (i + 1 < out_packets.size());
			if (has_cmd_after) {
				const auto& next = out_packets[i + 1];
				const uint32_t cmd_nop = static_cast<uint32_t>(
				    xc7series::Command::NOP);
				const uint32_t cmd_iprog =
				    static_cast<uint32_t>(
				        xc7series::Command::IPROG);
				has_cmd_after =
				    (next->opcode() == Packet::Opcode::Write &&
				     next->address() ==
				         ConfigurationRegister::CMD &&
				     next->data().size() == 1 &&
				     (next->data()[0] == cmd_nop ||
				      next->data()[0] == cmd_iprog));
			}
			if (!has_cmd_after) {
				throw std::invalid_argument(
				    "configuration package has no CMD NULL "
				    "write after WBSTAR");
			}
			out_packets[i + 1].reset(
			    new ConfigurationPacketWithPayload<
			        1, ConfigurationRegister>(
			        Packet::Opcode::Write,
			        ConfigurationRegister::CMD,
			        {static_cast<uint32_t>(
			            xc7series::Command::IPROG)}));
		}
		packet.reset(new ConfigurationPacketWithPayload<
		             1, ConfigurationRegister>(
		    Packet::Opcode::Write, ConfigurationRegister::WBSTAR,
		    {wbstar}));
		return;
	}
	throw std::invalid_argument(
	    "configuration package has no WBSTAR write");
}

template <>
void Configuration<Series7>::enableCrc(
    Series7::ConfigurationPackage& out_packets) {
	using ConfigurationRegister = Series7::ConfRegType;
	using Packet = ConfigurationPacket<ConfigurationRegister>;
	uint32_t crc = 0;
	bool seen_fdri = false;
	absl::optional<size_t> target_idx;
	uint32_t target_crc = 0;
	auto last_reg = ConfigurationRegister::CRC;

	// Scan and validate the full package before mutating anything so that
	// any exception leaves out_packets unchanged.
	for (size_t i = 0; i < out_packets.size(); ++i) {
		const auto& packet = out_packets[i];
		if (packet->opcode() != Packet::Opcode::Write) {
			continue;
		}
		if (packet->header_type() == TYPE1) {
			last_reg = packet->address();
		}
		const ConfigurationRegister reg = last_reg;
		if (reg == ConfigurationRegister::FDRI &&
		    !packet->data().empty()) {
			seen_fdri = true;
		}
		if (reg == ConfigurationRegister::CRC &&
		    packet->data().size() == 1) {
			throw std::invalid_argument(
			    "configuration package already has a CRC write");
		}
		if (reg == ConfigurationRegister::CMD &&
		    packet->data().size() == 1 &&
		    packet->data()[0] ==
		        static_cast<uint32_t>(xc7series::Command::RCRC)) {
			if (seen_fdri && !target_idx.has_value()) {
				target_idx = i;
				target_crc = crc;
			} else {
				crc = 0;
			}
			continue;
		}
		const uint32_t reg_addr = static_cast<uint32_t>(reg);
		for (uint32_t word : packet->data()) {
			crc = xc7series::icap_crc(reg_addr, word, crc);
		}
	}
	if (!target_idx.has_value()) {
		throw std::invalid_argument(
		    "configuration package has no post-FDRI RCRC write");
	}
	out_packets[*target_idx].reset(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        Packet::Opcode::Write, ConfigurationRegister::CRC,
	        {target_crc}));
}

template <>
void Configuration<UltraScale>::createConfigurationPackage(
    UltraScale::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<UltraScale::Part>& part) {
	using ArchType = UltraScale;
	using ConfigurationRegister = ArchType::ConfRegType;
	// Initialization sequence
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::TIMER, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::WBSTAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::NOP)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::UNKNOWN, {0x0}));

	// Configuration Options 0
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::COR0, {0x38003fe5}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::COR1, {0x400000}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::IDCODE, {part->idcode()}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::SWITCH)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x1}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL0, {0x101}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL1, {0x0}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::WCFG)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());

	// Frame data write
	out_packets.emplace_back(new ConfigurationPacket<ConfigurationRegister>(
	    TYPE1, ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::FDRI, {}));
	out_packets.emplace_back(new ConfigurationPacket<ConfigurationRegister>(
	    TYPE2, ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::FDRI, packet_data));

	// Finalization sequence
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::GRESTORE)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::LFRM)}));
	for (int ii = 0; ii < 100; ++ii) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::START)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x3be0000}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x101}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL0, {0x101}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::DESYNC)}));
	for (int ii = 0; ii < 400; ++ii) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}
}

template <>
void Configuration<UltraScalePlus>::createConfigurationPackage(
    UltraScalePlus::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<UltraScalePlus::Part>& part) {
	using ArchType = UltraScalePlus;
	using ConfigurationRegister = ArchType::ConfRegType;
	// Initialization sequence
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::TIMER, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::WBSTAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::NOP)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::UNKNOWN, {0x0}));

	// Configuration Options 0
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::COR0, {0x38003fe5}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::COR1, {0x400000}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::IDCODE, {part->idcode()}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::SWITCH)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x1}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL0, {0x101}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL1, {0x0}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x0}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::WCFG)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());

	// Frame data write
	out_packets.emplace_back(new ConfigurationPacket<ConfigurationRegister>(
	    TYPE1, ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::FDRI, {}));
	out_packets.emplace_back(new ConfigurationPacket<ConfigurationRegister>(
	    TYPE2, ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	    ConfigurationRegister::FDRI, packet_data));

	// Finalization sequence
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::GRESTORE)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::LFRM)}));
	for (int ii = 0; ii < 100; ++ii) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::START)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::FAR, {0x3be0000}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::MASK, {0x101}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CTL0, {0x101}));
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::RCRC)}));
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(new NopPacket<ConfigurationRegister>());
	out_packets.emplace_back(
	    new ConfigurationPacketWithPayload<1, ConfigurationRegister>(
	        ConfigurationPacket<ConfigurationRegister>::Opcode::Write,
	        ConfigurationRegister::CMD,
	        {static_cast<uint32_t>(xc7series::Command::DESYNC)}));
	for (int ii = 0; ii < 400; ++ii) {
		out_packets.emplace_back(
		    new NopPacket<ConfigurationRegister>());
	}
}
}  // namespace xilinx
}  // namespace prjxray
