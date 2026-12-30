/*
 * Copyright (C) 2017-2020  The Project X-Ray Authors.
 *
 * Use of this source code is governed by a ISC-style
 * license that can be found in the LICENSE file or at
 * https://opensource.org/licenses/ISC
 *
 * SPDX-License-Identifier: ISC
 */
#ifndef PRJXRAY_LIB_XILINX_CONFIGURATION_H_
#define PRJXRAY_LIB_XILINX_CONFIGURATION_H_

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <type_traits>

#include <absl/status/status.h>
#include <absl/status/statusor.h>
#include <absl/types/span.h>

#include <prjxray/bit_ops.h>
#include <prjxray/xilinx/architectures.h>
#include <prjxray/xilinx/frames.h>

namespace prjxray {
namespace xilinx {

// The error InitWithPackets returns when a bitstream is for another part.
inline absl::Status IdcodeMismatchError(uint32_t bitstream_idcode,
                                        uint32_t part_idcode) {
	std::ostringstream message;
	message << std::hex << std::setfill('0') << "Bitstream IDCODE 0x"
	        << std::setw(8) << bitstream_idcode
	        << " does not match the part's IDCODE 0x" << std::setw(8)
	        << part_idcode;
	return absl::InvalidArgumentError(message.str());
}

// The error InitWithPackets returns when a compressed bitstream uses MFWR in a
// way it does not know. Reading on would leave frames out.
inline absl::Status UnsupportedMfwrError(const std::string& reason) {
	return absl::UnimplementedError("Unsupported compressed bitstream: " +
	                                reason);
}

// Returns whether a packet reads MFWR or uses the reserved opcode on it. Only
// writes to MFWR are known; a NOP does nothing.
template <typename ArchType>
bool IsMfwrRead(
    const ConfigurationPacket<typename ArchType::ConfRegType>& packet) {
	using Opcode = typename ConfigurationPacket<
	    typename ArchType::ConfRegType>::Opcode;
	return packet.address() == ArchType::ConfRegType::MFWR &&
	       packet.opcode() != Opcode::Write &&
	       packet.opcode() != Opcode::NOP;
}

template <typename ArchType>
class Configuration {
       public:
	using FrameMap = std::map<typename ArchType::FrameAddress,
	                          absl::Span<const uint32_t>>;
	using PacketData = std::vector<uint32_t>;

	// Returns a configuration, i.e. collection of frame addresses
	// and corresponding data from a collection of configuration packets,
	// or an error if the packets are not for this part or use MFWR in a way
	// that is not known.
	template <typename Collection>
	static absl::StatusOr<Configuration<ArchType>> InitWithPackets(
	    const typename ArchType::Part& part,
	    Collection& packets);

	// Creates the complete configuration package which is later on
	// used by the bitstream writer to generate the bitstream file.
	// The pacakge forms a sequence suitable for Xilinx devices.
	// The programming sequence for Series-7 is taken from
	// https://www.kc8apf.net/2018/05/unpacking-xilinx-7-series-bitstreams-part-2/
	static void createConfigurationPackage(
	    typename ArchType::ConfigurationPackage& out_packets,
	    const PacketData& packet_data,
	    absl::optional<typename ArchType::Part>& part);

	// Adds the packets that tell the device how to read the rest of the
	// bitstream from SPI flash: the bus width (1, 2 or 4) and whether
	// the flash takes 32-bit addresses. This matches what Vivado writes
	// for BITSTREAM.CONFIG.SPI_BUSWIDTH and
	// BITSTREAM.CONFIG.SPI_32BIT_ADDR: a write of the BSPI register and a
	// BSPI_READ command right after the first packet. Call it after
	// createConfigurationPackage. Only Series-7 has it.
	static void addSpiReadOptions(
	    typename ArchType::ConfigurationPackage& out_packets,
	    int bus_width,
	    bool address_32bit);

	// Sets the master configuration clock rate in the COR0 write that
	// createConfigurationPackage adds, like Vivado's
	// BITSTREAM.CONFIG.CONFIGRATE. mhz must be one of the nominal rates
	// Vivado accepts: 3, 6, 9, 12, 16, 22, 26, 33, 40, 50 or 66. Only
	// Series-7 has it.
	static void setConfigRate(
	    typename ArchType::ConfigurationPackage& out_packets,
	    int mhz);

	// Makes the bitstream smaller, like Vivado's
	// BITSTREAM.GENERAL.COMPRESS: in each row, frames with the same data
	// are written once and then copied to the other addresses (MFWR).
	// Call it after createConfigurationPackage. frames must have all the
	// frames of the part. packet_data is the one
	// createConfigurationPackage took: it is replaced by the frames that
	// are still written, and the packets point to it. A package that is
	// already compressed is an error. Only Series-7 has it.
	static void compressFrames(
	    typename ArchType::ConfigurationPackage& out_packets,
	    const typename Frames<ArchType>::Frames2Data& frames,
	    PacketData& packet_data);

	// Returns the payload for a type 2 packet
	// which allows for bigger payload compared to type 1.
	static PacketData createType2ConfigurationPacketData(
	    const typename Frames<ArchType>::Frames2Data& frames,
	    absl::optional<typename ArchType::Part>& part);

	// Returns whether the frames use DCI in any I/O bank. frames must have
	// all the frames of the part. Only Series-7 has it.
	static bool usesDci(
	    const typename Frames<ArchType>::Frames2Data& frames);

	// Sets the startup phase that waits for DCI to match, 0 to 6, or 7 not
	// to wait, in the COR0 write that createConfigurationPackage adds.
	// This is Vivado's BITSTREAM.STARTUP.MATCH_CYCLE. Only Series-7 has
	// it.
	static void setMatchCycle(
	    typename ArchType::ConfigurationPackage& out_packets,
	    uint32_t match_cycle);

	// Enables or disables configuration fallback (UG470 CTL0 bit 10,
	// ConfigFallback: 0 = enabled, 1 = disabled), like Vivado's
	// BITSTREAM.CONFIG.CONFIGFALLBACK. Updates every CTL0 write in the
	// package. Only Series-7 has it.
	static void setEnableFallback(
	    typename ArchType::ConfigurationPackage& out_packets,
	    bool enable);

	// Sets the watchdog timer register value (UG470 TIMER: bit 30
	// TIMER_CFG_MON, bit 31 TIMER_USR_MON, bits [29:0] counter) verbatim
	// in the header TIMER write. Unlike Vivado's
	// BITSTREAM.CONFIG.TIMER_CFG, bit 30 is not added automatically. Only
	// Series-7 has it.
	static void setWatchdogTimer(
	    typename ArchType::ConfigurationPackage& out_packets,
	    uint32_t timer_value);

	// Sets the Warm Boot Start Address register value (UG470 WBSTAR) in
	// the header WBSTAR write. When trigger_iprog is true (default), also
	// replaces the immediately following CMD NULL write with CMD IPROG so
	// the FPGA jumps automatically on power-on, matching Vivado's
	// BITSTREAM.CONFIG.NEXT_CONFIG_ADDR. Only Series-7 has it.
	static void setWarmBootStartAddress(
	    typename ArchType::ConfigurationPackage& out_packets,
	    uint32_t wbstar,
	    bool trigger_iprog = true);

	// Replaces the post-frame RCRC command with a hardware CRC32C check
	// packet computed over all register writes since the preceding RCRC,
	// like Vivado's BITSTREAM.GENERAL.CRC=Enable. Call this last, after
	// all other header and frame transformations. Only Series-7 has it.
	static void enableCrc(
	    typename ArchType::ConfigurationPackage& out_packets);

	Configuration(const typename ArchType::Part& part,
	              std::map<typename ArchType::FrameAddress,
	                       std::vector<uint32_t>>* frames)
	    : part_(part) {
		for (auto& frame : *frames) {
			frames_[frame.first] =
			    absl::Span<const uint32_t>(frame.second);
		}
	}

	Configuration(const typename ArchType::Part& part,
	              const FrameMap& frames)
	    : part_(part), frames_(std::move(frames)) {}

	const typename ArchType::Part& part() const { return part_; }
	const FrameMap& frames() const { return frames_; }
	void PrintFrameAddresses(FILE* fp);

       private:
	typename ArchType::Part part_;
	FrameMap frames_;
};

// The explicit specializations below are defined in configuration.cc.
// They must be declared before use in every translation unit
// ([temp.expl.spec]): without these declarations, a TU that calls
// createType2ConfigurationPacketData<Spartan6> instantiates the primary
// template defined further down in this header, and that COMDAT copy
// collides with the strong definition from configuration.cc when linking
// with mingw-w64 ld ("multiple definition"); ELF linkers silently
// resolve the collision in favour of the strong symbol.
template <>
Configuration<Spartan6>::PacketData
Configuration<Spartan6>::createType2ConfigurationPacketData(
    const Frames<Spartan6>::Frames2Data& frames,
    absl::optional<Spartan6::Part>& part);

template <>
void Configuration<Spartan6>::createConfigurationPackage(
    Spartan6::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<Spartan6::Part>& part);

template <>
void Configuration<Series7>::createConfigurationPackage(
    Series7::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<Series7::Part>& part);

template <>
void Configuration<Series7>::addSpiReadOptions(
    Series7::ConfigurationPackage& out_packets,
    int bus_width,
    bool address_32bit);

template <>
void Configuration<Series7>::setConfigRate(
    Series7::ConfigurationPackage& out_packets,
    int mhz);

template <>
void Configuration<Series7>::compressFrames(
    Series7::ConfigurationPackage& out_packets,
    const Frames<Series7>::Frames2Data& frames,
    PacketData& packet_data);

template <>
void Configuration<UltraScale>::createConfigurationPackage(
    UltraScale::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<UltraScale::Part>& part);

template <>
void Configuration<UltraScalePlus>::createConfigurationPackage(
    UltraScalePlus::ConfigurationPackage& out_packets,
    const PacketData& packet_data,
    absl::optional<UltraScalePlus::Part>& part);

template <>
bool Configuration<Series7>::usesDci(
    const Frames<Series7>::Frames2Data& frames);

template <>
void Configuration<Series7>::setMatchCycle(
    Series7::ConfigurationPackage& out_packets,
    uint32_t match_cycle);

template <typename ArchType>
typename Configuration<ArchType>::PacketData
Configuration<ArchType>::createType2ConfigurationPacketData(
    const typename Frames<ArchType>::Frames2Data& frames,
    absl::optional<typename ArchType::Part>& part) {
	PacketData packet_data;
	// Certain configuration frames blocks are separated by Zero Frames,
	// i.e. frames with words with all zeroes. For Series-7, US and US+
	// there zero frames separator consists of two frames.
	static const int kZeroFramesSeparatorWords =
	    ArchType::words_per_frame * 2;
	for (auto& frame : frames) {
		std::copy(frame.second.begin(), frame.second.end(),
		          std::back_inserter(packet_data));

		auto next_address = part->GetNextFrameAddress(frame.first);
		if (next_address &&
		    (next_address->block_type() != frame.first.block_type() ||
		     next_address->is_bottom_half_rows() !=
		         frame.first.is_bottom_half_rows() ||
		     next_address->row() != frame.first.row())) {
			packet_data.insert(packet_data.end(),
			                   kZeroFramesSeparatorWords, 0);
		}
	}
	packet_data.insert(packet_data.end(), kZeroFramesSeparatorWords, 0);
	return packet_data;
}

template <>
template <typename Collection>
absl::StatusOr<Configuration<Spartan6>>
Configuration<Spartan6>::InitWithPackets(const typename Spartan6::Part& part,
                                         Collection& packets) {
	using ArchType = Spartan6;
	// Registers that can be directly written to.
	uint32_t command_register = 0;
	uint32_t frame_address_register = 0;
	uint32_t mask_register = 0;
	__attribute__((unused)) uint32_t ctl1_register = 0;

	// Internal state machine for writes.
	bool start_new_write = false;
	typename ArchType::FrameAddress current_frame_address = 0;

	Configuration<ArchType>::FrameMap frames;
	for (auto packet : packets) {
		const bool is_mfwr_read = IsMfwrRead<ArchType>(packet);
		if (is_mfwr_read) {
			return UnsupportedMfwrError("MFWR is read");
		}
		if (packet.opcode() !=
		    ConfigurationPacket<
		        typename ArchType::ConfRegType>::Opcode::Write) {
			continue;
		}

		switch (packet.address()) {
			case ArchType::ConfRegType::MASK:
				if (packet.data().size() < 1)
					continue;
				mask_register = packet.data()[0];
				break;
			case ArchType::ConfRegType::CTL:
				if (packet.data().size() < 1)
					continue;
				ctl1_register =
				    packet.data()[0] & mask_register;
				break;
			case ArchType::ConfRegType::CMD:
				if (packet.data().size() < 1)
					continue;
				command_register = packet.data()[0];
				// Writes to CMD trigger an immediate action. In
				// the case of WCFG, that is just setting a flag
				// for the next FDRI.
				if (command_register == 0x1) {
					start_new_write = true;
				}
				break;
			case ArchType::ConfRegType::IDCODE: {
				// This really should be a two-word write.
				if (packet.data().size() < 2)
					continue;

				// If the IDCODE doesn't match our expected
				// part, consider the bitstream invalid.
				uint32_t idcode = (packet.data()[0] << 16) |
				                  (packet.data()[1]);
				if (idcode != part.idcode()) {
					return IdcodeMismatchError(
					    idcode, part.idcode());
				}
				break;
			}
			// UG380 describes the frame addressing scheme where two
			// words for FAR_MAJ update FAR_MAJ anda FAR_MIN -
			// FAR_MAJ comes first
			case ArchType::ConfRegType::FAR_MAJ: {
				size_t packet_size = packet.data().size();
				assert(packet_size < 3);
				if (packet_size < 1) {
					continue;
				} else if (packet_size < 2) {
					frame_address_register =
					    (packet.data()[0] & 0xFFFF) << 16;
				} else {
					frame_address_register =
					    ((packet.data()[0] & 0xFFFF)
					     << 16) |
					    (packet.data()[1] & 0xFFFF);
				}
				break;
			}
			case ArchType::ConfRegType::FAR_MIN:
				// This really should be a one-word write.
				if (packet.data().size() < 1)
					continue;

				frame_address_register |=
				    packet.data()[0] & 0x3FF;

				break;
			case ArchType::ConfRegType::FDRI: {
				if (start_new_write) {
					current_frame_address =
					    frame_address_register;
					start_new_write = false;
				}

				// Spartan6 frames are 65-words long.  Writes
				// to this register can be multiples of that to
				// do auto-incrementing block writes.

				for (size_t ii = 0; ii < packet.data().size();
				     ii += ArchType::words_per_frame) {
					frames[current_frame_address] =
					    packet.data().subspan(
					        ii, ArchType::words_per_frame);

					auto next_address =
					    part.GetNextFrameAddress(
					        current_frame_address);
					if (!next_address)
						break;

					current_frame_address = *next_address;
				}
				break;
			}
			case ArchType::ConfRegType::MFWR:
				return UnsupportedMfwrError(
				    "MFWR is only supported for Series7");
			default:
				break;
		}
	}

	return Configuration(part, frames);
}

template <typename ArchType>
template <typename Collection>
absl::StatusOr<Configuration<ArchType>>
Configuration<ArchType>::InitWithPackets(const typename ArchType::Part& part,
                                         Collection& packets) {
	// Registers that can be directly written to.
	uint32_t command_register = 0;
	uint32_t frame_address_register = 0;
	uint32_t mask_register = 0;
	uint32_t ctl1_register = 0;

	// Internal state machine for writes.
	bool start_new_write = false;
	typename ArchType::FrameAddress current_frame_address = 0;

	// A compressed bitstream (Vivado's BITSTREAM.GENERAL.COMPRESS) sends
	// equal frames once and copies them with MFWR. UG470 does not say how.
	// In what Vivado writes, the last frame of each FDRI write is special:
	//  - If the command MFW comes next, 8 words to MFWR write that frame at
	//    its own address. Then each write of FAR and 4 words to MFWR copy
	//    it to one more address.
	//  - If not, it is padding and must not be written: the frame at that
	//    address is a copy that was written before.
	// Anything else is an error.
	constexpr uint32_t kMfwCommand = 0x2;
	bool is_compressed = false;
	for (const auto& packet : packets) {
		const bool is_mfwr_read = IsMfwrRead<ArchType>(packet);
		if (is_mfwr_read) {
			return UnsupportedMfwrError("MFWR is read");
		}
		is_compressed |=
		    packet.opcode() ==
		        ConfigurationPacket<
		            typename ArchType::ConfRegType>::Opcode::Write &&
		    packet.address() == ArchType::ConfRegType::MFWR;
	}
	const bool is_series7 = std::is_same<ArchType, Series7>::value;
	if (is_compressed && !is_series7) {
		return UnsupportedMfwrError(
		    "MFWR is only supported for Series7");
	}
	absl::Span<const uint32_t> buffered_frame;
	// Where the next write to MFWR puts the buffered frame, and its size.
	absl::optional<typename ArchType::FrameAddress> mfwr_address;
	size_t mfwr_words = 0;
	auto is_zero = [](const absl::Span<const uint32_t>& words) {
		return std::all_of(words.begin(), words.end(),
		                   [](uint32_t word) { return word == 0; });
	};

	Configuration<ArchType>::FrameMap frames;
	for (auto packet : packets) {
		if (packet.opcode() !=
		    ConfigurationPacket<
		        typename ArchType::ConfRegType>::Opcode::Write) {
			continue;
		}

		switch (packet.address()) {
			case ArchType::ConfRegType::MASK:
				if (packet.data().size() < 1)
					continue;
				mask_register = packet.data()[0];
				break;
			case ArchType::ConfRegType::CTL1:
				if (packet.data().size() < 1)
					continue;
				ctl1_register =
				    packet.data()[0] & mask_register;
				break;
			case ArchType::ConfRegType::CMD: {
				if (packet.data().size() < 1)
					continue;
				const bool is_copy_missing =
				    command_register == kMfwCommand &&
				    mfwr_address;
				if (is_copy_missing) {
					return UnsupportedMfwrError(
					    "no MFWR write for a frame");
				}
				command_register = packet.data()[0];
				// Writes to CMD trigger an immediate action. In
				// the case of WCFG, that is just setting a flag
				// for the next FDIR.
				if (command_register == 0x1) {
					start_new_write = true;
				}
				break;
			}
			case ArchType::ConfRegType::IDCODE:
				// This really should be a one-word write.
				if (packet.data().size() < 1)
					continue;

				// If the IDCODE doesn't match our expected
				// part, consider the bitstream invalid.
				if (packet.data()[0] != part.idcode()) {
					return IdcodeMismatchError(
					    packet.data()[0], part.idcode());
				}
				break;
			case ArchType::ConfRegType::FAR: {
				// This really should be a one-word write.
				if (packet.data().size() < 1)
					continue;
				frame_address_register = packet.data()[0];

				// Per UG470, the command present in the CMD
				// register is executed each time the FAR
				// register is laoded with a new value.  As we
				// only care about WCFG commands, just check
				// that here.  CTRL1 is completely undocumented
				// but looking at generated bitstreams, bit 21
				// is used when per-frame CRC is enabled.
				// Setting this bit seems to inhibit the
				// re-execution of CMD during a FAR write.  In
				// practice, this is used so FAR writes can be
				// added in the bitstream to show progress
				// markers without impacting the actual write
				// operation.
				if (bit_field_get(ctl1_register, 21, 21) == 0 &&
				    command_register == 0x1) {
					start_new_write = true;
				}
				const bool is_copy =
				    is_compressed &&
				    command_register == kMfwCommand;
				if (is_copy) {
					if (mfwr_address) {
						return UnsupportedMfwrError(
						    "no MFWR write for a "
						    "frame");
					}
					mfwr_address = frame_address_register;
					mfwr_words = 4;
				}
				break;
			}
			case ArchType::ConfRegType::FDRI: {
				const bool is_frame_lost =
				    mfwr_address && (!start_new_write ||
				                     !is_zero(buffered_frame));
				const bool is_wcfg_missing =
				    is_compressed && command_register != 0x1;
				if (is_frame_lost || is_wcfg_missing) {
					return UnsupportedMfwrError(
					    "unexpected FDRI write");
				}
				buffered_frame = {};
				mfwr_address.reset();
				if (start_new_write) {
					current_frame_address =
					    frame_address_register;
					start_new_write = false;
				}

				// Number of words in configuration frames
				// depend on tje architecture.  Writes to this
				// register can be multiples of that number to
				// do auto-incrementing block writes.
				for (size_t ii = 0; ii < packet.data().size();
				     ii += ArchType::words_per_frame) {
					const bool is_buffered =
					    is_compressed &&
					    ii + ArchType::words_per_frame >=
					        packet.data().size();
					if (is_buffered) {
						buffered_frame =
						    packet.data().subspan(ii);
						mfwr_address =
						    current_frame_address;
						mfwr_words = 8;
						break;
					}

					frames[current_frame_address] =
					    packet.data().subspan(
					        ii, ArchType::words_per_frame);

					auto next_address =
					    part.GetNextFrameAddress(
					        current_frame_address);
					if (!next_address)
						break;

					// Bitstreams appear to have 2 frames of
					// padding between rows.
					if (next_address &&
					    (next_address->block_type() !=
					         current_frame_address
					             .block_type() ||
					     next_address
					             ->is_bottom_half_rows() !=
					         current_frame_address
					             .is_bottom_half_rows() ||
					     next_address->row() !=
					         current_frame_address.row())) {
						ii += 2 *
						      ArchType::words_per_frame;
					}
					current_frame_address = *next_address;
				}
				break;
			}
			case ArchType::ConfRegType::MFWR: {
				const bool is_known =
				    command_register == kMfwCommand &&
				    mfwr_address &&
				    buffered_frame.size() ==
				        ArchType::words_per_frame &&
				    packet.data().size() == mfwr_words &&
				    is_zero(packet.data());
				if (!is_known) {
					return UnsupportedMfwrError(
					    "unexpected MFWR write");
				}
				frames[*mfwr_address] = buffered_frame;
				mfwr_address.reset();
				break;
			}
			default:
				break;
		}
	}

	const bool is_last_frame_lost =
	    mfwr_address &&
	    (command_register == kMfwCommand || !is_zero(buffered_frame));
	if (is_last_frame_lost) {
		return UnsupportedMfwrError("the last frame is not written");
	}

	return Configuration(part, frames);
}

template <typename ArchType>
void Configuration<ArchType>::PrintFrameAddresses(FILE* fp) {
	fprintf(fp, "Frame addresses in bitstream: ");
	for (auto frame = frames_.begin(); frame != frames_.end(); ++frame) {
		fprintf(fp, "%08X", (int)frame->first);
		if (std::next(frame) != frames_.end()) {
			fprintf(fp, " ");
		} else {
			fprintf(fp, "\n");
		}
	}
}

}  // namespace xilinx
}  // namespace prjxray

#endif  // PRJXRAY_LIB_XILINX_CONFIGURATION_H_
