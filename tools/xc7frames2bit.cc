/*
 * Copyright (C) 2017-2020  The Project X-Ray Authors.
 *
 * Use of this source code is governed by a ISC-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/ISC
 *
 * SPDX-License-Identifier: ISC
 */
#include <iomanip>
#include <iostream>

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

namespace xilinx = prjxray::xilinx;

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

		if constexpr (std::is_same<ArchType, xilinx::Series7>::value) {
			const bool uses_dci =
			    xilinx::Configuration<ArchType>::usesDci(
			        frames.getFrames());
			xilinx::Configuration<ArchType>::setMatchCycle(
			    configuration_package, *parseMatchCycle(uses_dci));
		}

		// Write bitstream
		auto bitstream_writer =
		    xilinx::BitstreamWriter<ArchType>(configuration_package);
		if (bitstream_writer.writeBitstream(
		        configuration_package, FLAGS_part_name, FLAGS_frm_file,
		        "xc7frames2bit", FLAGS_output_file)) {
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
