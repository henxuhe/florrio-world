#pragma once

// Server -> client reliable command payloads for build 52618cae
// (docs/protocol/transport.md, "内层可靠命令").
//
// A reliable frame body is sequence:varuint + command:varuint + payload; this
// header decodes the command and its payload. Unknown commands are reported as
// known=false with the remaining bytes left in `tail` (never guessed past).

#include <bit>
#include <cstdint>
#include <span>
#include <string>

#include "../wire/reliable.hpp"

namespace florr::client::net {

struct ServerCommand {
  std::uint32_t id = 0;
  bool known = false;

  // identity / notice text
  std::string text;
  // notice colour
  std::uint8_t red = 0, green = 0, blue = 0;
  // profile / settings / initialize blob length and bytes
  std::uint32_t length = 0;
  std::span<const std::uint8_t> blob;
  // pickup_notice / craft_result descriptor and counts
  std::uint32_t item_type = 0;
  std::uint8_t rarity = 0;
  std::uint32_t count = 0;
  std::uint32_t consumed = 0;
  bool success = false;
  // lightning_arc
  float coords[4] = {};
  unsigned coord_count = 0;
  // hit_flash / combat_number
  std::uint32_t handle = 0;
  std::uint8_t kind = 0;
  float amount = 0;
  // unknown command: opaque remainder
  std::span<const std::uint8_t> tail;
};

namespace detail {

struct Cursor {
  std::span<const std::uint8_t> bytes;
  bool u8(std::uint8_t& out) {
    if (bytes.empty()) return false;
    out = bytes.front();
    bytes = bytes.subspan(1);
    return true;
  }
  bool u16(std::uint16_t& out) {
    if (bytes.size() < 2) return false;
    out = static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
    bytes = bytes.subspan(2);
    return true;
  }
  bool u32(std::uint32_t& out) {
    if (bytes.size() < 4) return false;
    out = static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
          (static_cast<std::uint32_t>(bytes[2]) << 16) |
          (static_cast<std::uint32_t>(bytes[3]) << 24);
    bytes = bytes.subspan(4);
    return true;
  }
  bool f32(float& out) {
    std::uint32_t raw = 0;
    if (!u32(raw)) return false;
    out = std::bit_cast<float>(raw);
    return true;
  }
  bool varuint(std::uint32_t& out) { return wire::read_varuint(bytes, out); }
  bool cstring(std::string& out, std::size_t limit = 4096) {
    for (std::size_t i = 0; i <= limit; ++i) {
      if (i >= bytes.size()) return false;
      if (bytes[i] == 0) {
        out.assign(reinterpret_cast<const char*>(bytes.data()), i);
        bytes = bytes.subspan(i + 1);
        return true;
      }
    }
    return false;
  }
  bool typed_u32(std::uint32_t& out) {
    if (bytes.size() < 4) return false;
    if (!wire::decode_typed_u32(bytes.first(4), out)) return false;
    bytes = bytes.subspan(4);
    return true;
  }
  bool descriptor(std::uint32_t& type, std::uint8_t& rarity) {
    if (!varuint(type)) return false;
    rarity = 0;
    if (type != 0 && !u8(rarity)) return false;
    return true;
  }
  bool take(std::uint32_t n, std::span<const std::uint8_t>& out) {
    if (bytes.size() < n) return false;
    out = bytes.first(n);
    bytes = bytes.subspan(n);
    return true;
  }
};

}  // namespace detail

// Decodes one server command from the payload cursor (after sequence).
inline bool decode_server_command(std::span<const std::uint8_t> body, ServerCommand& out) {
  detail::Cursor cursor{body};
  if (!cursor.varuint(out.id)) return false;
  switch (out.id) {
    case 91:  // identity
      out.known = cursor.cstring(out.text);
      return out.known;
    case 78: {  // notice
      if (!cursor.cstring(out.text)) return false;
      out.known = cursor.u8(out.red) && cursor.u8(out.green) && cursor.u8(out.blue);
      return out.known;
    }
    case 72:  // profile
    case 43:  // settings
    case 90:  // initialize
      if (!cursor.varuint(out.length)) return false;
      out.known = cursor.take(out.length, out.blob);
      return out.known;
    case 70:  // pickup_notice: descriptor + count varuint
      if (!cursor.descriptor(out.item_type, out.rarity)) return false;
      out.known = cursor.varuint(out.count);
      return out.known;
    case 45: {  // craft_result
      std::uint8_t ok = 0;
      if (!cursor.u8(ok)) return false;
      out.success = ok != 0;
      if (!cursor.descriptor(out.item_type, out.rarity)) return false;
      out.known = cursor.varuint(out.count) && cursor.varuint(out.consumed);
      return out.known;
    }
    case 10:  // warp_start
    case 6:   // warp_end
    case 82:  // passkey_failed
      out.known = cursor.bytes.empty();
      return out.known;
    case 62:  // lightning_arc: four f32
      out.coord_count = 4;
      for (auto& value : out.coords) {
        if (!cursor.f32(value)) return false;
      }
      out.known = true;
      return true;
    case 97:  // hit_flash: typed I handle + strength u8
      if (!cursor.typed_u32(out.handle)) return false;
      out.known = cursor.u8(out.kind);
      return out.known;
    case 5:  // combat_number: typed I handle + kind u8 + amount f32
      if (!cursor.typed_u32(out.handle)) return false;
      if (!cursor.u8(out.kind)) return false;
      out.known = cursor.f32(out.amount);
      return out.known;
    case 96:  // passkey_challenge blob
    case 3:   // passkey_unknown blob
      out.blob = cursor.bytes;
      out.length = static_cast<std::uint32_t>(cursor.bytes.size());
      out.known = true;
      return true;
    default:
      out.known = false;
      out.tail = cursor.bytes;
      return true;
  }
}

}  // namespace florr::client::net
