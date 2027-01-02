#pragma once

// Bandwidth-reduced world snapshot (protocol v2): decoder and state applier.
//
// Wire layout and encoding rules: docs/client/protocol-v2-bandwidth.md.
// Semantics follow the v1 world snapshot (docs/protocol/projection.md):
// entity handles keep slot|generation, deletion needs the full handle, sparse
// fields omit unchanged state, field ids and payload encodings are unchanged
// (except that transform fields 29/30/32 move into the record transform block).
//
// Exception-free: the client wasm build uses -fno-exceptions.

#include "../wire/protocol_v2.hpp"
#include "../wire/reliable.hpp"
#include "components.hpp"
#include "snapshot_decoder.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace florr::client::world {

// The view state lives on the fixed view entity (server world_projection.hpp).
inline constexpr std::uint32_t v2_view_handle = 32770;

inline constexpr std::size_t max_v2_entities = 32767;
inline constexpr std::size_t max_v2_view_split = 32;
inline constexpr std::size_t max_v2_field_count = 256;

// Frame flags.
inline constexpr std::uint8_t v2_frame_baseline = 0x01;
inline constexpr std::uint8_t v2_frame_has_view = 0x02;
inline constexpr std::uint8_t v2_frame_has_deletions = 0x04;
inline constexpr std::uint8_t v2_frame_has_entities = 0x08;
inline constexpr std::uint8_t v2_frame_has_commands = 0x10;
inline constexpr std::uint8_t v2_frame_known = 0x1f;

// View block flag bits.
inline constexpr std::uint8_t v2_view_camera_x = 0x01;
inline constexpr std::uint8_t v2_view_camera_y = 0x02;
inline constexpr std::uint8_t v2_view_zoom = 0x04;
inline constexpr std::uint8_t v2_view_flags = 0x08;
inline constexpr std::uint8_t v2_view_follow = 0x10;
inline constexpr std::uint8_t v2_view_split = 0x20;
inline constexpr std::uint8_t v2_view_camera_absolute = 0x40;
inline constexpr std::uint8_t v2_view_known = 0x7f;

// Entity record flags.
inline constexpr std::uint8_t v2_record_has_fields = 0x01;
inline constexpr std::uint8_t v2_record_has_transform = 0x02;
inline constexpr std::uint8_t v2_record_is_new = 0x04;
inline constexpr std::uint8_t v2_record_arriving = 0x08;
inline constexpr std::uint8_t v2_record_absolute = 0x10;
inline constexpr std::uint8_t v2_record_has_angle = 0x20;
inline constexpr std::uint8_t v2_record_angle_absolute = 0x40;
inline constexpr std::uint8_t v2_record_has_parent = 0x80;

// ---- Quantization helpers -------------------------------------------------

// Position/camera quantum: Q4 = 1/16 world unit. Exact for all gameplay
// coordinates; well inside float32 visual precision.
inline bool position_to_q4(float value, std::int32_t& out) {
  if (!std::isfinite(value)) return false;
  const double scaled = static_cast<double>(value) * 16.0;
  if (scaled < -2147483648.0 || scaled > 2147483647.0) return false;
  out = static_cast<std::int32_t>(std::llround(scaled));
  return true;
}

inline float q4_to_position(std::int32_t value) {
  return static_cast<float>(static_cast<double>(value) / 16.0);
}

// Zoom quantum: Q12.
inline bool zoom_to_q12(float value, std::uint32_t& out) {
  if (!std::isfinite(value)) return false;
  const double scaled = static_cast<double>(value) * 4096.0;
  if (scaled < 0.0 || scaled > 4294967295.0) return false;
  out = static_cast<std::uint32_t>(std::llround(scaled));
  return true;
}

inline float q12_to_zoom(std::uint32_t value) {
  return static_cast<float>(static_cast<double>(value) / 4096.0);
}

inline std::uint32_t zigzag_encode(std::int32_t value) {
  return (static_cast<std::uint32_t>(value) << 1) ^ static_cast<std::uint32_t>(value >> 31);
}

inline std::int32_t zigzag_decode(std::uint32_t value) {
  return static_cast<std::int32_t>((value >> 1) ^ (~(value & 1u) + 1u));
}

// ---- Decoded structures ---------------------------------------------------

struct V2Field {
  std::uint32_t id = 0;
  FieldType type = FieldType::unknown;
  std::span<const std::uint8_t> payload;
};

struct V2EntityRecord {
  std::uint32_t handle = 0;
  std::uint8_t flags = 0;
  bool has_fields = false;
  bool has_transform = false;
  bool is_new = false;
  bool arriving = false;
  bool absolute = false;
  bool has_angle = false;
  bool angle_absolute = false;
  bool has_parent = false;

  // is_new geometry block.
  std::uint8_t radius_flags = 0;
  float radius = 0.0f;
  std::uint16_t angle = 0;
  std::uint32_t parent = 0;

  // Transform values: absolute Q4 (is_new / absolute), or Q4 delta.
  std::int32_t x_q4 = 0;
  std::int32_t y_q4 = 0;
  std::int16_t angle_delta = 0;

  std::vector<V2Field> fields;
  std::span<const std::uint8_t> raw;
};

struct V2View {
  std::uint8_t flags = 0;
  bool camera_absolute = false;
  bool has_camera_x = false;
  bool has_camera_y = false;
  std::int32_t camera_x_q4 = 0;
  std::int32_t camera_y_q4 = 0;
  bool has_zoom = false;
  std::uint32_t zoom_q12 = 0;
  bool has_view_flags = false;
  std::uint8_t view_flags = 0;
  bool has_follow = false;
  std::uint32_t follow = 0;
  bool has_split = false;
  std::vector<std::uint32_t> split_handles;
};

struct V2WorldFrame {
  std::uint32_t epoch = 0;
  std::uint32_t tick = 0;
  std::uint32_t input_ack = 0;
  std::uint8_t flags = 0;
  bool baseline = false;
  bool has_view = false;
  bool has_deletions = false;
  bool has_entities = false;
  bool has_commands = false;
  V2View view;
  std::vector<std::uint32_t> deleted;
  std::vector<V2EntityRecord> entities;
  std::span<const std::uint8_t> commands;
};

namespace detail {

inline bool read_svarint(SnapshotReader& reader, std::int32_t& out) {
  std::uint32_t raw = 0;
  if (!reader.varuint(raw)) return false;
  out = zigzag_decode(raw);
  return true;
}

inline bool v2_add_q4(std::int32_t& value, std::int32_t delta) {
  const std::int64_t next = static_cast<std::int64_t>(value) + delta;
  if (next < std::numeric_limits<std::int32_t>::min() ||
      next > std::numeric_limits<std::int32_t>::max()) {
    return false;
  }
  value = static_cast<std::int32_t>(next);
  return true;
}

}  // namespace detail

// Decodes one outer v2 world snapshot frame. All returned spans point into
// `frame`; the caller keeps the frame alive.
inline bool decode_world_snapshot_v2(std::span<const std::uint8_t> frame, V2WorldFrame& out,
                                     std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };
  out = V2WorldFrame{};
  if (frame.empty()) return fail("empty frame");
  if (frame[0] != wire::v2::world_snapshot_opcode) return fail("not a v2 world snapshot");
  SnapshotReader reader(frame.subspan(1));
  if (!reader.varuint(out.epoch) || !reader.varuint(out.tick) ||
      !reader.varuint(out.input_ack)) {
    return fail("truncated v2 world header");
  }
  if (!reader.u8(out.flags)) return fail("missing v2 frame flags");
  if ((out.flags & static_cast<std::uint8_t>(~v2_frame_known)) != 0) {
    return fail("reserved v2 frame flag");
  }
  out.baseline = (out.flags & v2_frame_baseline) != 0;
  out.has_view = (out.flags & v2_frame_has_view) != 0;
  out.has_deletions = (out.flags & v2_frame_has_deletions) != 0;
  out.has_entities = (out.flags & v2_frame_has_entities) != 0;
  out.has_commands = (out.flags & v2_frame_has_commands) != 0;

  std::uint32_t body_bytes = 0;
  if (!reader.varuint(body_bytes)) return fail("missing v2 body size");
  std::span<const std::uint8_t> body_span;
  if (!reader.take(body_bytes, body_span)) return fail("v2 body exceeds frame");
  SnapshotReader body(body_span);

  if (out.has_view) {
    std::uint8_t vflags = 0;
    if (!body.u8(vflags)) return fail("truncated v2 view block");
    if ((vflags & static_cast<std::uint8_t>(~v2_view_known)) != 0) {
      return fail("reserved v2 view flag");
    }
    V2View& view = out.view;
    view.flags = vflags;
    view.camera_absolute = (vflags & v2_view_camera_absolute) != 0;
    view.has_camera_x = (vflags & v2_view_camera_x) != 0;
    view.has_camera_y = (vflags & v2_view_camera_y) != 0;
    view.has_zoom = (vflags & v2_view_zoom) != 0;
    view.has_view_flags = (vflags & v2_view_flags) != 0;
    view.has_follow = (vflags & v2_view_follow) != 0;
    view.has_split = (vflags & v2_view_split) != 0;
    if (view.camera_absolute && !(view.has_camera_x && view.has_camera_y)) {
      return fail("v2 absolute camera needs both axes");
    }
    if (view.has_camera_x && !detail::read_svarint(body, view.camera_x_q4)) {
      return fail("truncated v2 camera_x");
    }
    if (view.has_camera_y && !detail::read_svarint(body, view.camera_y_q4)) {
      return fail("truncated v2 camera_y");
    }
    if (view.has_zoom && !body.varuint(view.zoom_q12)) return fail("truncated v2 zoom");
    if (view.has_view_flags && !body.u8(view.view_flags)) {
      return fail("truncated v2 view flags");
    }
    if (view.has_follow && !body.varuint(view.follow)) return fail("truncated v2 follow handle");
    if (view.has_split) {
      std::uint32_t count = 0;
      if (!body.varuint(count) || count > max_v2_view_split) {
        return fail("invalid v2 split count");
      }
      view.split_handles.reserve(count);
      std::uint32_t previous = 0;
      for (std::uint32_t i = 0; i < count; ++i) {
        std::int32_t delta = 0;
        if (!detail::read_svarint(body, delta)) return fail("truncated v2 split handle");
        const std::int64_t next = static_cast<std::int64_t>(previous) + delta;
        if (next <= 0 || next > 0xffffffffll) return fail("invalid v2 split handle");
        previous = static_cast<std::uint32_t>(next);
        if (previous == v2_view_handle) return fail("v2 view handle in split list");
        view.split_handles.push_back(previous);
      }
    }
  }

  if (out.has_deletions) {
    std::uint32_t count = 0;
    if (!body.varuint(count) || count > max_deletion_count) {
      return fail("invalid v2 deletion count");
    }
    out.deleted.reserve(count);
    std::uint32_t previous = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
      std::uint32_t delta = 0;
      if (!body.varuint(delta) || delta == 0) return fail("invalid v2 deletion delta");
      const std::uint64_t next = static_cast<std::uint64_t>(previous) + delta;
      if (next > 0xffffffffull) return fail("v2 deletion handle overflow");
      previous = static_cast<std::uint32_t>(next);
      if (previous == 0 || previous == v2_view_handle) return fail("invalid v2 deleted handle");
      out.deleted.push_back(previous);
    }
  }

  if (out.has_entities) {
    std::uint32_t count = 0;
    if (!body.varuint(count) || count > max_v2_entities) {
      return fail("invalid v2 entity count");
    }
    out.entities.reserve(count);
    std::uint32_t previous_handle = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
      V2EntityRecord record;
      const auto record_start = body.position();
      std::uint32_t handle_delta = 0;
      if (!body.varuint(handle_delta) || handle_delta == 0) {
        return fail("invalid v2 entity handle delta");
      }
      const std::uint64_t next_handle = static_cast<std::uint64_t>(previous_handle) + handle_delta;
      if (next_handle > 0xffffffffull) return fail("v2 entity handle overflow");
      previous_handle = static_cast<std::uint32_t>(next_handle);
      if (previous_handle == 0 || previous_handle == v2_view_handle) {
        return fail("invalid v2 entity handle");
      }
      record.handle = previous_handle;

      std::uint8_t flags = 0;
      if (!body.u8(flags)) return fail("truncated v2 entity record flags");
      record.flags = flags;
      record.has_fields = (flags & v2_record_has_fields) != 0;
      record.has_transform = (flags & v2_record_has_transform) != 0;
      record.is_new = (flags & v2_record_is_new) != 0;
      record.arriving = (flags & v2_record_arriving) != 0;
      record.absolute = (flags & v2_record_absolute) != 0;
      record.has_angle = (flags & v2_record_has_angle) != 0;
      record.angle_absolute = (flags & v2_record_angle_absolute) != 0;
      record.has_parent = (flags & v2_record_has_parent) != 0;

      if (record.is_new) {
        if (record.has_transform || record.absolute || record.has_angle ||
            record.angle_absolute || record.has_parent) {
          return fail("invalid v2 new-entity flag combination");
        }
      } else {
        if (record.arriving) return fail("v2 arriving without new entity");
        if (!record.has_transform && (record.absolute || record.has_angle ||
                                      record.angle_absolute || record.has_parent)) {
          return fail("invalid v2 transform flag combination");
        }
        if (record.angle_absolute && !record.has_angle) {
          return fail("v2 angle_absolute without angle");
        }
      }

      if (record.is_new) {
        if (!body.u8(record.radius_flags)) return fail("truncated v2 geometry radius flags");
        if (!body.f32(record.radius)) return fail("truncated v2 geometry radius");
        if (!std::isfinite(record.radius)) return fail("non-finite v2 geometry radius");
        if (!detail::read_svarint(body, record.x_q4) ||
            !detail::read_svarint(body, record.y_q4)) {
          return fail("truncated v2 geometry position");
        }
        if (!body.varuint(record.parent)) return fail("truncated v2 geometry parent");
        if (!body.u16le(record.angle)) return fail("truncated v2 geometry angle");
      } else if (record.has_transform) {
        if (!detail::read_svarint(body, record.x_q4) ||
            !detail::read_svarint(body, record.y_q4)) {
          return fail("truncated v2 transform position");
        }
        if (record.has_angle) {
          if (record.angle_absolute) {
            if (!body.u16le(record.angle)) return fail("truncated v2 absolute angle");
          } else {
            std::int32_t delta = 0;
            if (!detail::read_svarint(body, delta) ||
                delta < std::numeric_limits<std::int16_t>::min() ||
                delta > std::numeric_limits<std::int16_t>::max()) {
              return fail("invalid v2 angle delta");
            }
            record.angle_delta = static_cast<std::int16_t>(delta);
          }
        }
        if (record.has_parent && !body.varuint(record.parent)) {
          return fail("truncated v2 parent handle");
        }
      }

      if (record.has_fields) {
        std::uint32_t previous_field = 0;
        for (;;) {
          std::uint32_t raw = 0;
          if (!body.varuint(raw)) return fail("truncated v2 field tags");
          if (raw == tag_end) break;
          const std::uint32_t delta = raw ^ tag_xor;
          if (delta == 0 || delta > 0xffffffffu - previous_field) {
            return fail("invalid v2 field delta");
          }
          previous_field += delta;
          if (previous_field == 29 || previous_field == 30 || previous_field == 32) {
            return fail("v2 transform field in field list");
          }
          const auto type = field_type_for(previous_field);
          if (type == FieldType::unknown) return fail("unknown v2 field id");
          const auto payload_start = body.position();
          if (!detail::skip_field_payload(body, previous_field, type)) {
            return fail("invalid v2 field payload");
          }
          record.fields.push_back(
              V2Field{previous_field, type,
                      body_span.subspan(payload_start, body.position() - payload_start)});
          if (record.fields.size() > max_v2_field_count) return fail("too many v2 fields");
        }
      }

      record.raw = body_span.subspan(record_start, body.position() - record_start);
      out.entities.push_back(std::move(record));
    }
  }

  if (body.remaining() != 0) return fail("trailing v2 body bytes");
  if (out.has_commands) {
    out.commands = reader.rest();
  } else if (reader.remaining() != 0) {
    return fail("trailing v2 frame bytes");
  }
  return true;
}

namespace detail {

inline bool v2_set_angle(EntityState& entity, const V2EntityRecord& record) {
  if (record.angle_absolute) {
    entity.transform.angle = record.angle;
    return true;
  }
  const std::int32_t next = static_cast<std::int32_t>(entity.transform.angle) +
                            static_cast<std::int32_t>(record.angle_delta);
  entity.transform.angle = static_cast<std::uint16_t>(static_cast<std::uint32_t>(next) & 0xffffu);
  return true;
}

}  // namespace detail

// Applies a decoded v2 frame to the entity store: baseline clear, deletions,
// view block, then entity records in ascending handle order.
inline bool apply_world_snapshot_v2(const V2WorldFrame& frame, EntityStore& store,
                                    std::string& error) {
  if (frame.baseline) store.clear();
  for (const std::uint32_t handle : frame.deleted) store.remove(handle);

  if (frame.has_view) {
    const V2View& view_in = frame.view;
    EntityState& view = store.upsert(v2_view_handle);
    detail::mark_component(view, 13);
    if (view_in.camera_absolute) {
      view.view.camera_qx = view_in.camera_x_q4;
      view.view.camera_qy = view_in.camera_y_q4;
      view.view.camera_initialized = true;
    } else if (view_in.has_camera_x || view_in.has_camera_y) {
      if (!view.view.camera_initialized) {
        error = "v2 relative camera before absolute camera";
        return false;
      }
      if (view_in.has_camera_x &&
          !detail::v2_add_q4(view.view.camera_qx, view_in.camera_x_q4)) {
        error = "v2 camera_x overflow";
        return false;
      }
      if (view_in.has_camera_y &&
          !detail::v2_add_q4(view.view.camera_qy, view_in.camera_y_q4)) {
        error = "v2 camera_y overflow";
        return false;
      }
    }
    if ((view_in.camera_absolute || view_in.has_camera_x || view_in.has_camera_y) &&
        view.view.camera_initialized) {
      view.view.camera_x = q4_to_position(view.view.camera_qx);
      view.view.camera_y = q4_to_position(view.view.camera_qy);
    }
    if (view_in.has_zoom) view.view.zoom = q12_to_zoom(view_in.zoom_q12);
    if (view_in.has_view_flags) view.view.flags = view_in.view_flags;
    if (view_in.has_follow) view.view.follow = view_in.follow;
    if (view_in.has_split) view.view.split_handles = view_in.split_handles;
  }

  for (const V2EntityRecord& record : frame.entities) {
    EntityState& entity = store.upsert(record.handle);
    entity.arriving = record.arriving;
    if (record.is_new) {
      entity.radius.flags = record.radius_flags;
      entity.radius.radius = record.radius;
      entity.transform.qx = record.x_q4;
      entity.transform.qy = record.y_q4;
      entity.transform.x = q4_to_position(record.x_q4);
      entity.transform.y = q4_to_position(record.y_q4);
      entity.transform.angle = record.angle;
      entity.transform.parent = record.parent;
      detail::mark_component(entity, 4);
      detail::mark_component(entity, 7);
    } else if (record.has_transform) {
      if (!entity.has_component(7)) {
        error = "v2 transform for entity " + std::to_string(record.handle) +
                " without transform component";
        return false;
      }
      if (record.absolute) {
        entity.transform.qx = record.x_q4;
        entity.transform.qy = record.y_q4;
      } else {
        if (!detail::v2_add_q4(entity.transform.qx, record.x_q4) ||
            !detail::v2_add_q4(entity.transform.qy, record.y_q4)) {
          error = "v2 transform overflow for entity " + std::to_string(record.handle);
          return false;
        }
      }
      entity.transform.x = q4_to_position(entity.transform.qx);
      entity.transform.y = q4_to_position(entity.transform.qy);
      if (record.has_angle) detail::v2_set_angle(entity, record);
      if (record.has_parent) entity.transform.parent = record.parent;
    }
    for (const V2Field& field : record.fields) {
      const SnapshotField snapshot_field{field.id, field.type, field.payload};
      if (!install_field(entity, snapshot_field, error)) return false;
    }
  }
  return true;
}

}  // namespace florr::client::world
