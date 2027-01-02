#pragma once

// Reliable command stream and typed-I helpers recovered from build
// 52618caec8c835bda88ce34c17aa6214ef3f7f84 (docs/protocol/transport.md).
//
// Wire facts:
//  - reliable body: sequence:varuint + command:varuint + opaque payload
//  - the body after epoch is XORed with the 256-byte static key below, starting
//    at body index 0, then goes through the outer frame codec
//  - typed I (u32) is written as ROTL32(value, 17) little-endian
//
// Exception-free: the client wasm build uses -fno-exceptions.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace florr::client::wire {

inline constexpr std::size_t reliable_key_size = 256;
inline constexpr char reliable_key_hex[] =
    "6983bacf0dcd1befbed7f08fd9735589f7cb810364ed4dafb57d2f43c7a1657b"
    "f2d3862380160232becbabad2339ba527168290276bd64e522e705c282feb609"
    "c13b7dae15929c54b9bcc6b281879d17d1f9b694907f20a2198b744aeb77bc06"
    "6bf30a32dfc1a71e8dcda68347559cea33a75930517c1aced3f17444d7c40cac"
    "db84ca1fb642ca4230c9b12336c0b10a45d18f72de754655f88581f00e3f789"
    "99644bb142a5da02e274fb30a37726958756ca5ab9c5e91d2b3e57879d40c1a2"
    "c2ef25443b1149be902a08180ac91f8f66d40663bdb1b69f6a3c9e0940096d273"
    "8c4c75ef7d4a64cd0032808a23f518ecdd5e94bfee883c72a30774586a5b207b";

static_assert(sizeof(reliable_key_hex) - 1 == reliable_key_size * 2,
              "reliable key hex must be 512 hex digits");

constexpr std::uint8_t hex_nibble(char c) {
  if (c >= '0' && c <= '9') return static_cast<std::uint8_t>(c - '0');
  if (c >= 'a' && c <= 'f') return static_cast<std::uint8_t>(c - 'a' + 10);
  if (c >= 'A' && c <= 'F') return static_cast<std::uint8_t>(c - 'A' + 10);
  return 0;
}

constexpr std::array<std::uint8_t, reliable_key_size> parse_reliable_key() {
  std::array<std::uint8_t, reliable_key_size> key{};
  for (std::size_t i = 0; i < reliable_key_size; ++i) {
    key[i] = static_cast<std::uint8_t>(
        (hex_nibble(reliable_key_hex[i * 2]) << 4) | hex_nibble(reliable_key_hex[i * 2 + 1]));
  }
  return key;
}

inline constexpr std::array<std::uint8_t, reliable_key_size> reliable_key = parse_reliable_key();

inline void transform_reliable_body(std::span<std::uint8_t> body) {
  for (std::size_t i = 0; i < body.size(); ++i) body[i] ^= reliable_key[i % reliable_key.size()];
}

inline constexpr std::uint32_t rotl32(std::uint32_t value, unsigned count) {
  count &= 31;
  return count == 0 ? value : (value << count) | (value >> (32 - count));
}
inline constexpr std::uint32_t rotr32(std::uint32_t value, unsigned count) {
  count &= 31;
  return count == 0 ? value : (value >> count) | (value << (32 - count));
}

// typed I: application-level u32 on the wire (ROTL32(value, 17) little-endian).
inline bool decode_typed_u32(std::span<const std::uint8_t> bytes, std::uint32_t& out) {
  if (bytes.size() != 4) return false;
  const auto raw = static_cast<std::uint32_t>(bytes[0]) |
                   (static_cast<std::uint32_t>(bytes[1]) << 8) |
                   (static_cast<std::uint32_t>(bytes[2]) << 16) |
                   (static_cast<std::uint32_t>(bytes[3]) << 24);
  out = rotr32(raw, 17);
  return true;
}
inline std::array<std::uint8_t, 4> encode_typed_u32(std::uint32_t value) {
  const auto raw = rotl32(value, 17);
  return {static_cast<std::uint8_t>(raw & 0xff),
          static_cast<std::uint8_t>((raw >> 8) & 0xff),
          static_cast<std::uint8_t>((raw >> 16) & 0xff),
          static_cast<std::uint8_t>((raw >> 24) & 0xff)};
}

// unsigned LEB128 (max 5 bytes for u32).
inline bool read_varuint(std::span<const std::uint8_t>& bytes, std::uint32_t& out) {
  std::uint32_t result = 0;
  unsigned shift = 0;
  for (unsigned i = 0; i < 5; ++i) {
    if (bytes.empty()) return false;
    const std::uint8_t byte = bytes.front();
    bytes = bytes.subspan(1);
    result |= static_cast<std::uint32_t>(byte & 0x7f) << shift;
    if ((byte & 0x80) == 0) {
      out = result;
      return true;
    }
    shift += 7;
  }
  return false;
}
inline void write_varuint(std::vector<std::uint8_t>& out, std::uint32_t value) {
  while (value >= 0x80) {
    out.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
    value >>= 7;
  }
  out.push_back(static_cast<std::uint8_t>(value));
}

struct ReliableFrame {
  std::uint32_t sequence = 0;
  std::uint32_t command = 0;
  std::span<const std::uint8_t> payload;
};

inline bool parse_reliable(std::span<const std::uint8_t> body, ReliableFrame& out) {
  auto rest = body;
  if (!read_varuint(rest, out.sequence)) return false;
  if (!read_varuint(rest, out.command)) return false;
  out.payload = rest;
  return true;
}

inline std::vector<std::uint8_t> build_reliable(std::uint32_t sequence, std::uint32_t command,
                                                std::span<const std::uint8_t> payload) {
  std::vector<std::uint8_t> out;
  write_varuint(out, sequence);
  write_varuint(out, command);
  out.insert(out.end(), payload.begin(), payload.end());
  return out;
}

}  // namespace florr::client::wire
