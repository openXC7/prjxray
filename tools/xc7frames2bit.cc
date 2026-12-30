/*
 * Copyright (C) 2017-2020  The Project X-Ray Authors.
 *
 * Use of this source code is governed by a ISC-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/ISC
 *
 * SPDX-License-Identifier: ISC
 */
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <limits>
#include <set>
#include <type_traits>

#include <absl/strings/match.h>
#include <absl/types/optional.h>
#include <gflags/gflags.h>
#include <prjxray/xilinx/architectures.h>
#include <prjxray/xilinx/bitstream_writer.h>
#include <prjxray/xilinx/configuration.h>

DEFINE_string(part_name, "", "Name of the 7-series part");
DEFINE_string(part_file, "", "Definition file for target 7-series part");
DEFINE_string(
    frm_file,
    "",
    "File containing a list of frame deltas to be applied to the base "
    "bitstream.  Each line in the file is of the form: "
    "<frame_address> <word1>,...,<word101>.");
DEFINE_string(output_file, "", "Write bitstream to file");
DEFINE_string(match_cycle,
              "Auto",
              "Startup phase that waits for DCI to match, like Vivado's "
              "BITSTREAM.STARTUP.MATCH_CYCLE: Auto, NoWait or 0 to 6. Auto "
              "is 2 if the frames use DCI and NoWait if not. Series7 only.");
DEFINE_string(architecture,
              "Series7",
              "Architecture of the provided bitstream");
DEFINE_int32(spi_buswidth,
             0,
             "SPI flash bus width the device switches to after reading the "
             "start of the bitstream: 1, 2 or 4, like Vivado's "
             "BITSTREAM.CONFIG.SPI_BUSWIDTH. 0 (the default) adds no "
             "packets for it, as Vivado does when the property is not "
             "set. Series7 only.");
DEFINE_bool(spi_32bit_addr,
            false,
            "Read the SPI flash with 32-bit addresses, like Vivado's "
            "BITSTREAM.CONFIG.SPI_32BIT_ADDR. Without --spi_buswidth "
            "the bus width is 1, as in Vivado. Series7 only.");
DEFINE_int32(configrate,
             0,
             "Master configuration clock rate in MHz, like Vivado's "
             "BITSTREAM.CONFIG.CONFIGRATE: 3, 6, 9, 12, 16, 22, 26, 33, "
             "40, 50 or 66. 0 (the default) keeps the device default, "
             "3 MHz. Series7 only.");
DEFINE_bool(compress,
            false,
            "Write equal frames once and copy them, like Vivado's "
            "BITSTREAM.GENERAL.COMPRESS, for a smaller bitstream. "
            "Series7 only.");
DEFINE_bool(enable_fallback,
            false,
            "Enable configuration fallback (clear CTL0 bit 10), like "
            "Vivado's BITSTREAM.CONFIG.CONFIGFALLBACK=Enable. Series7 only.");
DEFINE_string(
    timer_cfg,
    "",
    "Raw 32-bit value written verbatim to the TIMER register (decimal or 0x "
    "hex; unlike Vivado's BITSTREAM.CONFIG.TIMER_CFG, bit 30 TIMER_CFG_MON "
    "is not added automatically, so pass e.g. 0x40280000 to enable the "
    "configuration watchdog). Series7 only.");
DEFINE_string(
    wbstar,
    "",
    "32-bit value for the WBSTAR register (decimal or 0x hex, e.g. "
    "0x00BE0000); also turns the following CMD NULL write into IPROG so "
    "the FPGA jumps automatically, like Vivado's "
    "BITSTREAM.CONFIG.NEXT_CONFIG_ADDR. Series7 only.");
DEFINE_bool(enable_crc,
            false,
            "Replace the post-frame RCRC with a computed hardware CRC32C "
            "check, like Vivado's BITSTREAM.GENERAL.CRC=Enable. "
            "Series7 only.");

namespace xilinx = prjxray::xilinx;

static absl::optional<uint32_t> parseUint32Flag(const std::string& text) {
	if (text.empty() ||
	    !std::isdigit(static_cast<unsigned char>(text[0]))) {
		return absl::nullopt;
	}
	int base = 10;
	const char* start = text.c_str();
	if (text.size() >= 2 && text[0] == '0' &&
	    (text[1] == 'x' || text[1] == 'X')) {
		if (text.size() == 2) {
			return absl::nullopt;
		}
		base = 16;
		start += 2;
		if (!std::isxdigit(static_cast<unsigned char>(*start))) {
			return absl::nullopt;
		}
	}
	char* end = nullptr;
	errno = 0;
	unsigned long long val = std::strtoull(start, &end, base);
	if (errno != 0 || end != text.c_str() + text.size() ||
	    val > std::numeric_limits<uint32_t>::max()) {
		return absl::nullopt;
	}
	return static_cast<uint32_t>(val);
}

// Returns the MATCH_CYCLE field of COR0 for --match_cycle, or nothing if the
// option is not valid.
static absl::optional<uint32_t> parseMatchCycle(bool uses_dci) {
	constexpr uint32_t kNoWait = 7;
	if (absl::EqualsIgnoreCase(FLAGS_match_cycle, "Auto")) {
		// What Vivado writes.
		return uses_dci ? 2 : kNoWait;
	}
	if (absl::EqualsIgnoreCase(FLAGS_match_cycle, "NoWait")) {
		return kNoWait;
	}
	const bool is_phase = FLAGS_match_cycle.size() == 1 &&
	                      FLAGS_match_cycle[0] >= '0' &&
	                      FLAGS_match_cycle[0] <= '6';
	if (is_phase) {
		return FLAGS_match_cycle[0] - '0';
	}
	return absl::nullopt;
}

struct Frames2BitWriter {
	template <typename T>
	int operator()(T& arg) {
		using ArchType = std::decay_t<decltype(arg)>;
		constexpr bool is_series7 =
		    std::is_same<ArchType, xilinx::Series7>::value;
		if (!is_series7 &&
		    (FLAGS_spi_buswidth || FLAGS_spi_32bit_addr ||
		     FLAGS_configrate || FLAGS_compress ||
		     FLAGS_enable_fallback || !FLAGS_timer_cfg.empty() ||
		     !FLAGS_wbstar.empty() || FLAGS_enable_crc)) {
			std::cerr
			    << "--spi_buswidth, --spi_32bit_addr, "
			       "--configrate, --compress, --enable_fallback, "
			       "--timer_cfg, --wbstar and --enable_crc are "
			       "only supported for Series7"
			    << std::endl;
			return 1;
		}
		if (FLAGS_spi_buswidth != 0 && FLAGS_spi_buswidth != 1 &&
		    FLAGS_spi_buswidth != 2 && FLAGS_spi_buswidth != 4) {
			std::cerr << "--spi_buswidth must be 1, 2 or 4"
			          << std::endl;
			return 1;
		}
		const std::set<int> config_rates{0,  3,  6,  9,  12, 16,
		                                 22, 26, 33, 40, 50, 66};
		if (!config_rates.count(FLAGS_configrate)) {
			std::cerr << "--configrate must be one of 3, 6, 9, 12, "
			             "16, 22, 26, 33, 40, 50 or 66"
			          << std::endl;
			return 1;
		}

		auto part = ArchType::Part::FromFile(FLAGS_part_file);
		if (!part) {
			std::cerr << "Part file " << FLAGS_part_file
			          << " not found or invalid" << std::endl;
			return 1;
		}

		// Read the frames from the input file
		xilinx::Frames<ArchType> frames;
		if (frames.readFrames(FLAGS_frm_file)) {
			std::cerr << "Frames file " << FLAGS_frm_file
			          << " not found or invalid" << std::endl;
			return 1;
		}

		if (std::is_same<ArchType, xilinx::Series7>::value ||
		    std::is_same<ArchType, xilinx::UltraScale>::value ||
		    std::is_same<ArchType, xilinx::UltraScalePlus>::value) {
			// A frame address the part does not have would still be
			// written, and every frame after it would land late.
			// This happens when the frames file was made for a
			// different part than --part_file describes.
			auto not_in_part = frames.findFramesNotInPart(part);
			for (auto& address : not_in_part) {
				std::cerr << "Frame address 0x" << std::hex
				          << std::setw(8) << std::setfill('0')
				          << static_cast<uint32_t>(address)
				          << std::dec << " is not in part file "
				          << FLAGS_part_file << std::endl;
			}
			const bool frames_fit_part = not_in_part.empty();
			if (!frames_fit_part) {
				std::cerr
				    << not_in_part.size()
				    << " frame address(es) in "
				    << FLAGS_frm_file
				    << " are not in the part; is "
				    << FLAGS_part_file
				    << " the part the frames were made for?"
				    << std::endl;
				return 1;
			}

			// In case the frames input file is missing some frames
			// that are in the tilegrid
			frames.addMissingFrames(part);
		}

		// Create data for the type 2 configuration packet with
		// information about all frames
		typename xilinx::Configuration<ArchType>::PacketData
		    configuration_packet_data(
		        xilinx::Configuration<ArchType>::
		            createType2ConfigurationPacketData(
		                frames.getFrames(), part));

		// Put together a configuration package
		typename ArchType::ConfigurationPackage configuration_package;
		xilinx::Configuration<ArchType>::createConfigurationPackage(
		    configuration_package, configuration_packet_data, part);
		if constexpr (is_series7) {
			// Vivado sets the bus width to 1 when only
			// SPI_32BIT_ADDR is given.
			if (FLAGS_spi_buswidth || FLAGS_spi_32bit_addr) {
				xilinx::Configuration<ArchType>::
				    addSpiReadOptions(configuration_package,
				                      FLAGS_spi_buswidth
				                          ? FLAGS_spi_buswidth
				                          : 1,
				                      FLAGS_spi_32bit_addr);
			}
			if (FLAGS_configrate) {
				xilinx::Configuration<ArchType>::setConfigRate(
				    configuration_package, FLAGS_configrate);
			}
			if (FLAGS_compress) {
				xilinx::Configuration<ArchType>::compressFrames(
				    configuration_package, frames.getFrames(),
				    configuration_packet_data);
			}
		}
		// Vivado pads a bitstream for 32-bit SPI addresses with
		// 256 more 0xFF bytes before the bus width detection
		// pattern.
		const size_t extra_padding_words =
		    FLAGS_spi_32bit_addr ? 256 / sizeof(uint32_t) : 0;

		if constexpr (std::is_same<ArchType, xilinx::Series7>::value) {
			const bool uses_dci =
			    xilinx::Configuration<ArchType>::usesDci(
			        frames.getFrames());
			xilinx::Configuration<ArchType>::setMatchCycle(
			    configuration_package, *parseMatchCycle(uses_dci));
			if (FLAGS_enable_fallback) {
				xilinx::Configuration<ArchType>::
				    setEnableFallback(configuration_package,
				                      true);
			}
			if (!FLAGS_timer_cfg.empty()) {
				auto timer_val =
				    parseUint32Flag(FLAGS_timer_cfg);
				if (!timer_val) {
					std::cerr
					    << "Invalid --timer_cfg value: "
					    << FLAGS_timer_cfg << std::endl;
					return 1;
				}
				xilinx::Configuration<ArchType>::
				    setWatchdogTimer(configuration_package,
				                     *timer_val);
			}
			if (!FLAGS_wbstar.empty()) {
				auto wbstar_val = parseUint32Flag(FLAGS_wbstar);
				if (!wbstar_val) {
					std::cerr << "Invalid --wbstar value: "
					          << FLAGS_wbstar << std::endl;
					return 1;
				}
				xilinx::Configuration<ArchType>::
				    setWarmBootStartAddress(
				        configuration_package, *wbstar_val);
			}
			if (FLAGS_enable_crc) {
				xilinx::Configuration<ArchType>::enableCrc(
				    configuration_package);
			}
		}

		// Write bitstream
		auto bitstream_writer =
		    xilinx::BitstreamWriter<ArchType>(configuration_package);
		if (bitstream_writer.writeBitstream(
		        configuration_package, FLAGS_part_name, FLAGS_frm_file,
		        "xc7frames2bit", FLAGS_output_file,
		        extra_padding_words)) {
			std::cerr << "Failed to write bitstream" << std::endl
			          << "Exitting" << std::endl;
			return 1;
		}
		return 0;
	}
};

int main(int argc, char* argv[]) {
	gflags::SetUsageMessage(argv[0]);
	gflags::ParseCommandLineFlags(&argc, &argv, true);
	const bool match_cycle_is_valid = parseMatchCycle(false).has_value();
	if (!match_cycle_is_valid) {
		std::cerr << "--match_cycle must be Auto, NoWait or 0 to 6"
		          << std::endl;
		return 1;
	}
	xilinx::Architecture::Container arch_container =
	    xilinx::ArchitectureFactory::create_architecture(
	        FLAGS_architecture);
	return std::visit(Frames2BitWriter(), arch_container);
}
