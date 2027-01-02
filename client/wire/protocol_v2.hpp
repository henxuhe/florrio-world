#pragma once

// Bandwidth-reduced protocol v2: outer opcodes and negotiation helpers.
//
// Design and byte layout: docs/client/protocol-v2-bandwidth.md.
// Frames still travel through the existing per-connection outer codec
// (client/wire/codec.hpp); opcode bytes below are the plaintext first byte
// after Codec::decode.
//
// Negotiation:
//   C -> S  [50, 2]  client advertises protocol v2 after the connection is
//                    established (build/hello succeeded).
//   S -> C  [6, 2]   server accepted v2 (anything else keeps v1).
//   S -> C  [7, ...] v2 world snapshot frames from then on; the first v2 frame
//                    must carry the baseline flag.
// A server that does not know opcode 50 simply never acks; the v1 stream keeps
// working unchanged.

#include <cstdint>
#include <span>
#include <vector>

namespace florr::client::wire::v2 {

inline constexpr std::uint8_t protocol_version = 2;

inline constexpr std::uint8_t client_protocol_opcode = 50;   // C -> S
inline constexpr std::uint8_t server_protocol_ack_opcode = 6;  // S -> C
inline constexpr std::uint8_t world_snapshot_opcode = 7;       // S -> C

// [50, version]
inline std::vector<std::uint8_t> build_client_protocol_request(std::uint8_t version = protocol_version) {
  return {client_protocol_opcode, version};
}

// [6, accepted_version] -> true when the frame is a well-formed ack.
// `accepted_version` must be checked by the caller (== protocol_version means
// switch the world decoder to v2; 0 or anything else keeps v1).
inline bool parse_protocol_ack(std::span<const std::uint8_t> frame,
                               std::uint8_t& accepted_version) {
  if (frame.size() != 2 || frame[0] != server_protocol_ack_opcode) return false;
  accepted_version = frame[1];
  return true;
}

}  // namespace florr::client::wire::v2
