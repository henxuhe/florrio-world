#pragma once

// World snapshot reader recovered from build
// 52618caec8c835bda88ce34c17aa6214ef3f7f84 (docs/protocol/projection.md and
// docs/protocol/transport.md).
//
// This is the client-side structural baseline used for protocol work: it
// decodes the outer world_snapshot frame, the deletion list, entity records
// (minimal full geometry + sparse fields) and the trailer. Embedded commands
// are returned as an opaque span; splitting them needs the command lengths and
// is the job of the command layer.
//
// Exception-free: the client wasm build uses -fno-exceptions.

#include "../wire/reliable.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace florr::client::world {

inline constexpr std::uint8_t world_snapshot_opcode = 1;
inline constexpr std::uint8_t entity_header_xor = 203;
inline constexpr std::uint8_t header_full = 1;
inline constexpr std::uint8_t header_arriving = 128;
inline constexpr std::uint8_t header_skip_components = 64;
inline constexpr std::uint8_t header_component_mask = 16;
inline constexpr std::uint8_t header_extended = 2;
inline constexpr std::uint32_t tag_xor = 1;
inline constexpr std::uint32_t tag_end = 1;
inline constexpr std::uint32_t max_component_id = 31;
inline constexpr std::size_t max_status_labels = 16;
inline constexpr std::size_t max_equipment_slots = 20;
inline constexpr std::size_t max_slot_petals = 8;
inline constexpr std::size_t max_social_slots = 100;
inline constexpr std::size_t max_unique_cooldowns = 119;
inline constexpr std::size_t max_shop_offers = 10;
inline constexpr std::size_t max_view_split = 32;
inline constexpr std::size_t max_string_bytes = 4096;
inline constexpr std::uint32_t max_deletion_count = 32767;
inline constexpr std::size_t snapshot_trailer_bytes = 2;

enum class FieldType : std::uint8_t {
  u8,
  u16le,
  typed_u32,
  f32,
  f64,
  varuint,
  descriptor,
  bytes14,
  equipment,
  indexed_handles8,
  loot_descriptor,
  pair,
  death_source,
  status_labels,
  string,
  rgb,
  assembler_offer,
  unique_cooldowns,
  shop_offers,
  indexed_u32,
  indexed_u8,
  indexed_u16,
  indexed_string,
  indexed_varuint,
  invite_one,
  invite_two,
  view_split,
  unknown,
};

constexpr FieldType field_type_for(std::uint32_t id) {
  switch (id) {
    case 1: case 2: case 3: case 6: case 11: case 17: case 23: case 24: case 25:
    case 27: case 28: case 33: case 38: case 52: case 60: case 62: case 89:
    case 15: case 41: case 66: case 71: case 7:
      return FieldType::u8;
    case 8: case 4: case 5: case 21: case 22: case 35: case 88: case 64: case 67:
    case 68:
      return FieldType::varuint;
    case 12:
      return FieldType::bytes14;
    case 13: case 20: case 29: case 30: case 47: case 50: case 51: case 55: case 16:
      return FieldType::f32;
    case 32: case 53:
      return FieldType::u16le;
    case 92: case 94: case 37:
      return FieldType::f64;
    case 18: case 61:
      return FieldType::descriptor;
    case 14:
      return FieldType::equipment;
    case 26:
      return FieldType::indexed_handles8;
    case 34:
      return FieldType::loot_descriptor;
    case 40:
      return FieldType::pair;
    case 44: case 100: case 101: case 102:
      return FieldType::typed_u32;
    case 45:
      return FieldType::death_source;
    case 56:
      return FieldType::status_labels;
    case 58: case 59: case 74: case 76: case 78: case 80:
      return FieldType::string;
    case 70:
      return FieldType::rgb;
    case 54:
      return FieldType::assembler_offer;
    case 117:
      return FieldType::unique_cooldowns;
    case 36:
      return FieldType::shop_offers;
    case 63: case 73: case 84:
      return FieldType::indexed_u32;
    case 65:
      return FieldType::indexed_varuint;
    case 75: case 87:
      return FieldType::indexed_u8;
    case 77:
      return FieldType::indexed_u16;
    case 69: case 72: case 79: case 81: case 83: case 85: case 86:
      return FieldType::indexed_string;
    case 46:
      return FieldType::invite_one;
    case 48:
      return FieldType::view_split;
    case 49:
      return FieldType::invite_two;
    default:
      return FieldType::unknown;
  }
}

class SnapshotReader {
 public:
  explicit SnapshotReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

  [[nodiscard]] std::size_t position() const { return position_; }
  [[nodiscard]] std::size_t remaining() const { return bytes_.size() - position_; }
  [[nodiscard]] std::span<const std::uint8_t> rest() const { return bytes_.subspan(position_); }

  bool take(std::size_t size, std::span<const std::uint8_t>& out) {
    if (size > remaining()) return false;
    out = bytes_.subspan(position_, size);
    position_ += size;
    return true;
  }
  bool skip(std::size_t size) {
    std::span<const std::uint8_t> ignored;
    return take(size, ignored);
  }
  bool u8(std::uint8_t& out) {
    std::span<const std::uint8_t> bytes;
    if (!take(1, bytes)) return false;
    out = bytes[0];
    return true;
  }
  bool u16le(std::uint16_t& out) {
    std::span<const std::uint8_t> bytes;
    if (!take(2, bytes)) return false;
    out = static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
    return true;
  }
  bool raw_u32(std::uint32_t& out) {
    std::span<const std::uint8_t> bytes;
    if (!take(4, bytes)) return false;
    out = static_cast<std::uint32_t>(bytes[0]) |
          (static_cast<std::uint32_t>(bytes[1]) << 8) |
          (static_cast<std::uint32_t>(bytes[2]) << 16) |
          (static_cast<std::uint32_t>(bytes[3]) << 24);
    return true;
  }
  bool typed_u32(std::uint32_t& out) {
    std::uint32_t raw = 0;
    if (!raw_u32(raw)) return false;
    out = wire::rotr32(raw, 17);
    return true;
  }
  bool f32(float& out) {
    std::uint32_t raw = 0;
    if (!raw_u32(raw)) return false;
    out = std::bit_cast<float>(raw);
    return true;
  }
  bool f64(double& out) {
    std::span<const std::uint8_t> bytes;
    if (!take(8, bytes)) return false;
    std::uint64_t raw = 0;
    for (unsigned i = 0; i < 8; ++i) raw |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
    out = std::bit_cast<double>(raw);
    return true;
  }
  // Unsigned LEB128 with the current-build limit: five groups, and the fifth
  // group may only carry the low four bits.
  bool varuint(std::uint32_t& out) {
    const auto start = position_;
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 5; ++i) {
      std::uint8_t byte = 0;
      if (!u8(byte)) {
        position_ = start;
        return false;
      }
      if (i == 4 && byte > 0x0f) {
        position_ = start;
        return false;
      }
      value |= static_cast<std::uint32_t>(byte & 0x7f) << (7 * i);
      if ((byte & 0x80) == 0) {
        out = value;
        return true;
      }
    }
    position_ = start;
    return false;
  }
  bool varuint64(std::uint64_t& out) {
    const auto start = position_;
    std::uint64_t value = 0;
    for (unsigned i = 0; i < 10; ++i) {
      std::uint8_t byte = 0;
      if (!u8(byte)) {
        position_ = start;
        return false;
      }
      if (i == 9 && byte > 1) {
        position_ = start;
        return false;
      }
      value |= static_cast<std::uint64_t>(byte & 0x7f) << (7 * i);
      if ((byte & 0x80) == 0) {
        out = value;
        return true;
      }
    }
    position_ = start;
    return false;
  }
  bool cstring(std::span<const std::uint8_t>& out, std::size_t limit = max_string_bytes) {
    const auto start = position_;
    for (std::size_t length = 0; length <= limit; ++length) {
      if (position_ >= bytes_.size()) {
        position_ = start;
        return false;
      }
      if (bytes_[position_++] == 0) {
        out = bytes_.subspan(start, length);
        return true;
      }
    }
    position_ = start;
    return false;
  }

 private:
  std::span<const std::uint8_t> bytes_;
  std::size_t position_{};
};

struct SnapshotField {
  std::uint32_t id = 0;
  FieldType type = FieldType::unknown;
  std::span<const std::uint8_t> payload;
};

struct SnapshotEntity {
  std::uint32_t handle = 0;
  std::uint8_t header = 0;
  bool full = false;
  bool arriving = false;
  bool omit_components = false;
  bool raw_mask = false;
  bool extended = false;
  std::vector<std::uint32_t> components;
  std::span<const std::uint8_t> geometry;
  std::vector<SnapshotField> fields;
  std::span<const std::uint8_t> raw;
};

struct WorldSnapshot {
  std::uint32_t epoch = 0;
  std::uint32_t tick = 0;
  std::uint32_t input_ack = 0;
  std::uint32_t block_bytes = 0;
  std::vector<std::uint32_t> deleted;
  std::vector<SnapshotEntity> entities;
  std::span<const std::uint8_t> trailer;
  std::span<const std::uint8_t> commands;
};

namespace detail {

inline bool indexed_tag(SnapshotReader& reader, std::uint32_t& previous, std::uint32_t max_slots,
                        bool& done) {
  std::uint32_t raw = 0;
  if (!reader.varuint(raw)) return false;
  if (raw == tag_end) {
    done = true;
    return true;
  }
  const auto delta = raw ^ tag_xor;
  if (delta == 0 || previous > max_slots || delta > max_slots - previous) return false;
  previous += delta;
  done = false;
  return true;
}

inline bool skip_indexed(SnapshotReader& reader, std::uint32_t max_slots,
                         FieldType element_type) {
  std::uint32_t previous = 0;
  for (;;) {
    bool done = false;
    if (!indexed_tag(reader, previous, max_slots, done)) return false;
    if (done) return true;
    switch (element_type) {
      case FieldType::indexed_u32:
        if (!reader.skip(4)) return false;
        break;
      case FieldType::indexed_u8:
        if (!reader.skip(1)) return false;
        break;
      case FieldType::indexed_u16:
        if (!reader.skip(2)) return false;
        break;
      case FieldType::indexed_varuint: {
        std::uint32_t ignored = 0;
        if (!reader.varuint(ignored)) return false;
        break;
      }
      case FieldType::indexed_string: {
        std::span<const std::uint8_t> ignored;
        if (!reader.cstring(ignored)) return false;
        break;
      }
      default:
        return false;
    }
  }
}

inline bool skip_field_payload(SnapshotReader& reader, std::uint32_t id, FieldType type) {
  switch (type) {
    case FieldType::u8:
      return reader.skip(1);
    case FieldType::u16le:
      return reader.skip(2);
    case FieldType::typed_u32:
    case FieldType::f32:
      return reader.skip(4);
    case FieldType::f64:
      return reader.skip(8);
    case FieldType::varuint: {
      std::uint32_t ignored = 0;
      return reader.varuint(ignored);
    }
    case FieldType::descriptor: {
      std::uint32_t kind = 0;
      if (!reader.varuint(kind)) return false;
      return kind == 0 || reader.skip(1);
    }
    case FieldType::bytes14:
      return reader.skip(14);
    case FieldType::equipment: {
      std::uint32_t previous = 0;
      for (;;) {
        bool done = false;
        if (!indexed_tag(reader, previous, max_equipment_slots, done)) return false;
        if (done) return true;
        std::uint32_t kind = 0;
        if (!reader.varuint(kind)) return false;
        if (kind != 0 && !reader.skip(1)) return false;
      }
    }
    case FieldType::indexed_handles8:
      return skip_indexed(reader, max_slot_petals, FieldType::indexed_u32);
    case FieldType::loot_descriptor: {
      std::uint32_t variant = 0;
      if (!reader.varuint(variant)) return false;
      if (variant == 0) {
        std::uint32_t kind = 0;
        if (!reader.varuint(kind)) return false;
        return reader.skip(1);
      }
      if (variant == 1) {
        std::uint32_t ignored = 0;
        return reader.varuint(ignored);
      }
      return false;
    }
    case FieldType::pair: {
      std::uint32_t first = 0;
      std::uint32_t second = 0;
      return reader.varuint(first) && reader.varuint(second);
    }
    case FieldType::death_source: {
      std::uint32_t variant = 0;
      if (!reader.varuint(variant)) return false;
      if (variant == 0) {
        std::span<const std::uint8_t> ignored;
        return reader.cstring(ignored);
      }
      if (variant == 1) {
        std::uint32_t mob = 0;
        return reader.varuint(mob) && reader.skip(1);
      }
      if (variant == 2) {
        std::uint32_t ignored = 0;
        return reader.varuint(ignored);
      }
      return false;
    }
    case FieldType::status_labels: {
      std::uint32_t previous = 0;
      for (;;) {
        bool done = false;
        if (!indexed_tag(reader, previous, max_status_labels, done)) return false;
        if (done) return true;
        std::uint8_t present = 0;
        if (!reader.u8(present)) return false;
        if (present == 0) continue;
        std::uint32_t variant = 0;
        if (!reader.varuint(variant)) return false;
        if (variant == 0) {
          std::uint32_t kind = 0;
          if (!reader.varuint(kind) || !reader.skip(2)) return false;
        } else if (variant == 2) {
          std::uint32_t talent = 0;
          if (!reader.varuint(talent) || !reader.skip(1)) return false;
        } else if (variant == 3) {
          std::uint32_t kind = 0;
          if (!reader.varuint(kind) || !reader.skip(1)) return false;
        } else {
          return false;
        }
        std::uint32_t number = 0;
        if (!reader.varuint(number)) return false;
      }
    }
    case FieldType::string: {
      std::span<const std::uint8_t> ignored;
      return reader.cstring(ignored, id == 58 || id == 59 ? 96 : max_string_bytes);
    }
    case FieldType::rgb:
      return reader.skip(3);
    case FieldType::assembler_offer: {
      std::uint8_t present = 0;
      if (!reader.u8(present)) return false;
      if (present == 0) return true;
      std::uint8_t recipe = 0;
      std::uint32_t rarity = 0;
      return reader.u8(recipe) && reader.varuint(rarity);
    }
    case FieldType::unique_cooldowns: {
      std::uint32_t previous = 0;
      for (;;) {
        bool done = false;
        if (!indexed_tag(reader, previous, max_unique_cooldowns, done)) return false;
        if (done) return true;
        std::uint64_t ignored = 0;
        if (!reader.varuint64(ignored)) return false;
      }
    }
    case FieldType::shop_offers: {
      for (std::size_t i = 0; i < max_shop_offers; ++i) {
        std::uint32_t type = 0;
        std::uint32_t discount = 0;
        if (!reader.varuint(type) || !reader.skip(1) || !reader.varuint(discount)) return false;
      }
      return true;
    }
    case FieldType::indexed_u32:
    case FieldType::indexed_u8:
    case FieldType::indexed_u16:
    case FieldType::indexed_string:
    case FieldType::indexed_varuint:
      return skip_indexed(reader, max_social_slots, type);
    case FieldType::invite_one: {
      std::uint8_t present = 0;
      if (!reader.u8(present)) return false;
      if (present == 0) return true;
      std::span<const std::uint8_t> ignored;
      return reader.cstring(ignored);
    }
    case FieldType::invite_two: {
      std::uint8_t present = 0;
      if (!reader.u8(present)) return false;
      if (present == 0) return true;
      std::span<const std::uint8_t> ignored;
      return reader.cstring(ignored) && reader.cstring(ignored);
    }
    case FieldType::view_split: {
      // Native field 48 (view split list, server projection.hpp): varuint
      // count, then one indexed tagged typed-u32 handle per follower (the
      // current writer always emits tag 0 = delta 1), then a tag terminator
      // when the list is non-empty.
      std::uint32_t count = 0;
      if (!reader.varuint(count) || count > max_view_split) return false;
      std::uint32_t previous = 0;
      for (std::uint32_t i = 0; i < count; ++i) {
        bool done = false;
        if (!indexed_tag(reader, previous, static_cast<std::uint32_t>(max_view_split), done) ||
            done) {
          return false;
        }
        if (!reader.skip(4)) return false;
      }
      if (count == 0) return true;
      std::uint32_t terminator = 0;
      return reader.varuint(terminator) && terminator == tag_end;
    }
    case FieldType::unknown:
      return false;
  }
  return false;
}

}  // namespace detail

// Decodes one outer world_snapshot frame (opcode + epoch + tick + input ACK +
// blockBytes + block + 2-byte trailer + embedded command region). The returned
// spans point into `frame`; the caller keeps the frame alive.
inline bool decode_world_snapshot(std::span<const std::uint8_t> frame, WorldSnapshot& out) {
  out = WorldSnapshot{};
  SnapshotReader reader(frame);
  std::uint8_t opcode = 0;
  if (!reader.u8(opcode) || opcode != world_snapshot_opcode) return false;
  if (!reader.varuint(out.epoch) || !reader.varuint(out.tick) ||
      !reader.varuint(out.input_ack) || !reader.varuint(out.block_bytes)) {
    return false;
  }
  std::span<const std::uint8_t> block;
  if (!reader.take(out.block_bytes, block)) return false;

  SnapshotReader body(block);
  std::uint32_t deletion_count = 0;
  if (!body.varuint(deletion_count) || deletion_count > max_deletion_count) return false;
  if (!body.skip(1)) return false;
  out.deleted.reserve(deletion_count);
  for (std::uint32_t i = 0; i < deletion_count; ++i) {
    std::uint32_t handle = 0;
    if (!body.typed_u32(handle) || handle == 0) return false;
    out.deleted.push_back(handle);
  }
  if (!body.skip(1)) return false;

  for (;;) {
    std::uint32_t handle = 0;
    if (!body.typed_u32(handle)) return false;
    if (handle == 0) break;

    SnapshotEntity entity;
    entity.handle = handle;
    const auto record_start = body.position();
    std::uint8_t wire_header = 0;
    if (!body.u8(wire_header)) return false;
    entity.header = static_cast<std::uint8_t>(wire_header ^ entity_header_xor);
    entity.full = (entity.header & header_full) != 0;
    entity.arriving = (entity.header & header_arriving) != 0;
    entity.omit_components = (entity.header & header_skip_components) != 0;
    entity.raw_mask = (entity.header & header_component_mask) != 0;
    entity.extended = (entity.header & header_extended) != 0;

    if (!entity.omit_components) {
      if (entity.raw_mask) {
        std::uint32_t mask = 0;
        if (!body.raw_u32(mask)) return false;
        for (std::uint32_t id = 1; id <= max_component_id; ++id) {
          if ((mask >> id) & 1u) entity.components.push_back(id);
        }
      } else {
        std::uint32_t previous = 0;
        for (;;) {
          std::uint32_t raw = 0;
          if (!body.varuint(raw)) return false;
          if (raw == tag_end) break;
          const auto delta = raw ^ tag_xor;
          if (delta == 0 || delta > max_component_id - previous) return false;
          previous += delta;
          entity.components.push_back(previous);
        }
      }
    }

    if (entity.full) {
      if (entity.extended || entity.components.size() != 2 ||
          entity.components[0] != 4 || entity.components[1] != 7) {
        return false;
      }
      const auto geometry_start = body.position();
      std::uint8_t radius_flags = 0;
      float radius = 0;
      float x = 0;
      float y = 0;
      std::uint32_t parent = 0;
      std::uint16_t angle = 0;
      if (!body.u8(radius_flags) || !body.f32(radius) || !body.f32(x) || !body.f32(y) ||
          !body.typed_u32(parent) || !body.u16le(angle)) {
        return false;
      }
      entity.geometry = block.subspan(geometry_start, body.position() - geometry_start);
    } else {
      std::uint32_t previous = 0;
      for (;;) {
        std::uint32_t raw = 0;
        if (!body.varuint(raw)) return false;
        if (raw == tag_end) break;
        const auto delta = raw ^ tag_xor;
        if (delta == 0 || delta > 0xffffffffu - previous) return false;
        previous += delta;
        const auto type = field_type_for(previous);
        if (type == FieldType::unknown) return false;
        const auto payload_start = body.position();
        if (!detail::skip_field_payload(body, previous, type)) return false;
        entity.fields.push_back(
            SnapshotField{previous, type, block.subspan(payload_start, body.position() - payload_start)});
      }
    }

    entity.raw = block.subspan(record_start, body.position() - record_start);
    out.entities.push_back(std::move(entity));
  }
  if (body.position() != block.size()) return false;
  if (!reader.take(snapshot_trailer_bytes, out.trailer)) return false;
  out.commands = reader.rest();
  return true;
}

}  // namespace florr::client::world
