#pragma once

// Reference encoder for protocol v2 world snapshots.
//
// Lives on the client side as an executable specification for the server
// encoder: tests encode a sequence of intended world states, decode and apply
// the bytes with snapshot_v2.hpp, and compare against the intended state.
// Wire format: docs/client/protocol-v2-bandwidth.md.

#include "snapshot_v2.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace florr::client::world {

struct V2EncodeField {
  std::uint32_t id = 0;
  std::vector<std::uint8_t> payload;
};

struct V2EncodeView {
  bool present = false;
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

struct V2EncodeEntity {
  std::uint32_t handle = 0;
  bool is_new = false;
  bool arriving = false;
  bool force_absolute = false;
  std::uint8_t radius_flags = 0;
  float radius = 0.0f;
  std::int32_t qx = 0;
  std::int32_t qy = 0;
  std::uint16_t angle = 0;
  std::uint32_t parent = 0;
  // Ascending field ids; payload bytes follow the v1 payload encodings.
  std::vector<V2EncodeField> fields;
};

// Per-connection encoder memory ("last sent" state).
struct V2EncoderState {
  struct SentEntity {
    std::int32_t qx = 0;
    std::int32_t qy = 0;
    std::uint16_t angle = 0;
    std::uint32_t parent = 0;
    std::map<std::uint32_t, std::vector<std::uint8_t>> fields;
  };

  bool view_initialized = false;
  std::int32_t camera_qx = 0;
  std::int32_t camera_qy = 0;
  std::uint32_t zoom_q12 = 0;
  std::uint8_t view_flags = 0;
  std::uint32_t follow = 0;
  std::vector<std::uint32_t> split_handles;
  std::map<std::uint32_t, SentEntity> entities;
  std::uint32_t epoch = 0;
  std::uint32_t tick = 0;
};

namespace detail {

struct V2Writer {
  std::vector<std::uint8_t> bytes;

  void u8(std::uint8_t value) { bytes.push_back(value); }
  void u16(std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xff));
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
  }
  void raw_u32(std::uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
  }
  void f32(float value) {
    std::uint32_t raw = 0;
    std::memcpy(&raw, &value, sizeof(raw));
    raw_u32(raw);
  }
  void varuint(std::uint32_t value) {
    while (value >= 0x80) {
      bytes.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
      value >>= 7;
    }
    bytes.push_back(static_cast<std::uint8_t>(value));
  }
  void svarint(std::int32_t value) { varuint(zigzag_encode(value)); }
  void append(std::span<const std::uint8_t> data) {
    bytes.insert(bytes.end(), data.begin(), data.end());
  }
};

inline bool v2_write_split(V2Writer& writer, const std::vector<std::uint32_t>& handles) {
  std::uint32_t previous = 0;
  for (const std::uint32_t handle : handles) {
    if (handle == 0 || handle == v2_view_handle || handle <= previous) return false;
    previous = handle;
  }
  writer.varuint(static_cast<std::uint32_t>(handles.size()));
  previous = 0;
  for (const std::uint32_t handle : handles) {
    const std::int64_t delta = static_cast<std::int64_t>(handle) - previous;
    if (delta > std::numeric_limits<std::int32_t>::max()) return false;
    writer.svarint(static_cast<std::int32_t>(delta));
    previous = handle;
  }
  return true;
}

inline bool v2_write_field_tags(V2Writer& writer, const std::vector<V2EncodeField>& fields) {
  std::uint32_t previous = 0;
  for (const V2EncodeField& field : fields) {
    if (field.id == 0 || field.id <= previous || field.id == 29 || field.id == 30 ||
        field.id == 32) {
      return false;
    }
    if (field_type_for(field.id) == FieldType::unknown) return false;
    const std::uint32_t delta = field.id - previous;
    writer.varuint(delta ^ tag_xor);
    writer.append(field.payload);
    previous = field.id;
  }
  writer.varuint(tag_end);
  return true;
}

}  // namespace detail

// Encodes one v2 world snapshot frame. `baseline` clears the encoder's entity
// memory and requires `view` to be an absolute camera. `out` receives the
// outer frame bytes (opcode 7 ...); the caller applies the outer codec.
inline bool encode_world_snapshot_v2(V2EncoderState& state, std::uint32_t epoch,
                                     std::uint32_t tick, std::uint32_t input_ack, bool baseline,
                                     const std::vector<std::uint32_t>& deleted,
                                     const V2EncodeView& view,
                                     const std::vector<V2EncodeEntity>& entities,
                                     std::span<const std::uint8_t> commands,
                                     std::vector<std::uint8_t>& out, std::string& error) {
  auto fail = [&](const char* message) {
    error = message;
    return false;
  };

  // ---- validation -------------------------------------------------------
  std::uint32_t previous = 0;
  for (const std::uint32_t handle : deleted) {
    if (handle == 0 || handle == v2_view_handle || handle <= previous) {
      return fail("invalid v2 deletion list");
    }
    previous = handle;
  }
  previous = 0;
  for (const V2EncodeEntity& entity : entities) {
    if (entity.handle == 0 || entity.handle == v2_view_handle || entity.handle <= previous) {
      return fail("invalid v2 entity order");
    }
    previous = entity.handle;
    if (entity.is_new && !std::isfinite(entity.radius)) {
      return fail("non-finite v2 entity radius");
    }
    std::uint32_t field_previous = 0;
    for (const V2EncodeField& field : entity.fields) {
      if (field.id == 0 || field.id <= field_previous || field.id == 29 || field.id == 30 ||
          field.id == 32 || field_type_for(field.id) == FieldType::unknown) {
        return fail("invalid v2 field list");
      }
      field_previous = field.id;
    }
  }

  V2EncoderState next = state;
  if (baseline) {
    next.entities.clear();
    next.view_initialized = false;
  }
  for (const std::uint32_t handle : deleted) next.entities.erase(handle);

  // ---- view block -------------------------------------------------------
  std::uint8_t view_flags_out = 0;
  detail::V2Writer view_payload;
  if (view.present) {
    if (!next.view_initialized) {
      if (!(view.camera_absolute && view.has_camera_x && view.has_camera_y)) {
        return fail("first v2 view must be absolute with both camera axes");
      }
      view_flags_out = v2_view_camera_absolute | v2_view_camera_x | v2_view_camera_y;
      view_payload.svarint(view.camera_x_q4);
      view_payload.svarint(view.camera_y_q4);
      next.camera_qx = view.camera_x_q4;
      next.camera_qy = view.camera_y_q4;
      next.view_initialized = true;
      if (view.has_zoom) {
        view_flags_out |= v2_view_zoom;
        view_payload.varuint(view.zoom_q12);
        next.zoom_q12 = view.zoom_q12;
      }
      if (view.has_view_flags) {
        view_flags_out |= v2_view_flags;
        view_payload.u8(view.view_flags);
        next.view_flags = view.view_flags;
      }
      if (view.has_follow) {
        view_flags_out |= v2_view_follow;
        view_payload.varuint(view.follow);
        next.follow = view.follow;
      }
      if (view.has_split) {
        if (!detail::v2_write_split(view_payload, view.split_handles)) {
          return fail("invalid v2 split list");
        }
        view_flags_out |= v2_view_split;
        next.split_handles = view.split_handles;
      }
    } else {
      if (view.camera_absolute) {
        if (!(view.has_camera_x && view.has_camera_y)) {
          return fail("absolute v2 camera needs both axes");
        }
        if (view.camera_x_q4 != next.camera_qx || view.camera_y_q4 != next.camera_qy) {
          view_flags_out |= v2_view_camera_absolute | v2_view_camera_x | v2_view_camera_y;
          view_payload.svarint(view.camera_x_q4);
          view_payload.svarint(view.camera_y_q4);
          next.camera_qx = view.camera_x_q4;
          next.camera_qy = view.camera_y_q4;
        }
      } else {
        const bool send_x = view.has_camera_x && view.camera_x_q4 != next.camera_qx;
        const bool send_y = view.has_camera_y && view.camera_y_q4 != next.camera_qy;
        if (send_x) {
          const std::int64_t delta =
              static_cast<std::int64_t>(view.camera_x_q4) - next.camera_qx;
          if (delta < std::numeric_limits<std::int32_t>::min() ||
              delta > std::numeric_limits<std::int32_t>::max()) {
            return fail("v2 camera_x delta overflow");
          }
          view_flags_out |= v2_view_camera_x;
          view_payload.svarint(static_cast<std::int32_t>(delta));
          next.camera_qx = view.camera_x_q4;
        }
        if (send_y) {
          const std::int64_t delta =
              static_cast<std::int64_t>(view.camera_y_q4) - next.camera_qy;
          if (delta < std::numeric_limits<std::int32_t>::min() ||
              delta > std::numeric_limits<std::int32_t>::max()) {
            return fail("v2 camera_y delta overflow");
          }
          view_flags_out |= v2_view_camera_y;
          view_payload.svarint(static_cast<std::int32_t>(delta));
          next.camera_qy = view.camera_y_q4;
        }
      }
      if (view.has_zoom && view.zoom_q12 != next.zoom_q12) {
        view_flags_out |= v2_view_zoom;
        view_payload.varuint(view.zoom_q12);
        next.zoom_q12 = view.zoom_q12;
      }
      if (view.has_view_flags && view.view_flags != next.view_flags) {
        view_flags_out |= v2_view_flags;
        view_payload.u8(view.view_flags);
        next.view_flags = view.view_flags;
      }
      if (view.has_follow && view.follow != next.follow) {
        view_flags_out |= v2_view_follow;
        view_payload.varuint(view.follow);
        next.follow = view.follow;
      }
      if (view.has_split && view.split_handles != next.split_handles) {
        if (!detail::v2_write_split(view_payload, view.split_handles)) {
          return fail("invalid v2 split list");
        }
        view_flags_out |= v2_view_split;
        next.split_handles = view.split_handles;
      }
    }
  }
  const bool has_view = view_flags_out != 0;

  // ---- entity records ---------------------------------------------------
  std::vector<std::vector<std::uint8_t>> records;
  std::uint32_t last_handle = 0;
  for (const V2EncodeEntity& entity : entities) {
    V2EncoderState::SentEntity sent;
    bool have_sent = false;
    if (!entity.is_new) {
      const auto found = next.entities.find(entity.handle);
      if (found == next.entities.end()) {
        return fail("v2 transform for unknown entity");
      }
      sent = found->second;
      have_sent = true;
    }

    std::uint8_t flags = 0;
    detail::V2Writer tail;

    if (entity.is_new) {
      flags |= v2_record_is_new;
      if (entity.arriving) flags |= v2_record_arriving;
      tail.u8(entity.radius_flags);
      tail.f32(entity.radius);
      tail.svarint(entity.qx);
      tail.svarint(entity.qy);
      tail.varuint(entity.parent);
      tail.u16(entity.angle);

      V2EncoderState::SentEntity fresh;
      fresh.qx = entity.qx;
      fresh.qy = entity.qy;
      fresh.angle = entity.angle;
      fresh.parent = entity.parent;
      for (const V2EncodeField& field : entity.fields) {
        fresh.fields[field.id] = field.payload;
      }
      next.entities[entity.handle] = std::move(fresh);
    } else {
      (void)have_sent;
      const std::int64_t dx = static_cast<std::int64_t>(entity.qx) - sent.qx;
      const std::int64_t dy = static_cast<std::int64_t>(entity.qy) - sent.qy;
      const bool absolute = entity.force_absolute ||
                            dx < std::numeric_limits<std::int32_t>::min() ||
                            dx > std::numeric_limits<std::int32_t>::max() ||
                            dy < std::numeric_limits<std::int32_t>::min() ||
                            dy > std::numeric_limits<std::int32_t>::max();
      const bool position_changed = dx != 0 || dy != 0;
      const bool angle_changed = entity.angle != sent.angle;
      const std::uint16_t angle_wrap =
          static_cast<std::uint16_t>(entity.angle - sent.angle);
      const std::int16_t angle_delta = static_cast<std::int16_t>(angle_wrap);
      const std::int32_t angle_magnitude = angle_delta < 0 ? -static_cast<std::int32_t>(angle_delta)
                                                           : static_cast<std::int32_t>(angle_delta);
      const bool angle_absolute = angle_changed && (entity.force_absolute || angle_magnitude > 16384);
      const bool parent_changed = entity.parent != sent.parent;

      if (absolute || position_changed || angle_changed || parent_changed) {
        flags |= v2_record_has_transform;
        if (absolute) {
          flags |= v2_record_absolute;
          tail.svarint(entity.qx);
          tail.svarint(entity.qy);
        } else if (position_changed) {
          tail.svarint(static_cast<std::int32_t>(dx));
          tail.svarint(static_cast<std::int32_t>(dy));
        }
        if (angle_changed) {
          flags |= v2_record_has_angle;
          if (angle_absolute) {
            flags |= v2_record_angle_absolute;
            tail.u16(entity.angle);
          } else {
            tail.svarint(angle_delta);
          }
        }
        if (parent_changed) {
          flags |= v2_record_has_parent;
          tail.varuint(entity.parent);
        }
      }

      std::vector<V2EncodeField> emitted;
      for (const V2EncodeField& field : entity.fields) {
        const auto before = sent.fields.find(field.id);
        if (before == sent.fields.end() || before->second != field.payload) {
          emitted.push_back(field);
        }
      }
      if (!emitted.empty()) flags |= v2_record_has_fields;

      if (flags == 0) continue;  // nothing changed: omit the record

      V2EncoderState::SentEntity updated = sent;
      updated.qx = entity.qx;
      updated.qy = entity.qy;
      updated.angle = entity.angle;
      updated.parent = entity.parent;
      for (const V2EncodeField& field : emitted) updated.fields[field.id] = field.payload;
      next.entities[entity.handle] = std::move(updated);

      detail::V2Writer fields_writer;
      if (!emitted.empty()) {
        if (!detail::v2_write_field_tags(fields_writer, emitted)) {
          return fail("invalid v2 field payload");
        }
      }
      detail::V2Writer record;
      record.varuint(entity.handle - last_handle);
      record.u8(flags);
      record.append(tail.bytes);
      if (!emitted.empty()) record.append(fields_writer.bytes);
      records.push_back(std::move(record.bytes));
      last_handle = entity.handle;
      continue;
    }

    if (!entity.fields.empty()) flags |= v2_record_has_fields;
    detail::V2Writer fields_writer;
    if (!entity.fields.empty()) {
      if (!detail::v2_write_field_tags(fields_writer, entity.fields)) {
        return fail("invalid v2 field payload");
      }
    }
    detail::V2Writer record;
    record.varuint(entity.handle - last_handle);
    record.u8(flags);
    record.append(tail.bytes);
    if (!entity.fields.empty()) record.append(fields_writer.bytes);
    records.push_back(std::move(record.bytes));
    last_handle = entity.handle;
  }

  // ---- assemble frame ---------------------------------------------------
  detail::V2Writer body;
  if (has_view) {
    body.u8(view_flags_out);
    body.append(view_payload.bytes);
  }
  const bool has_deletions = !deleted.empty();
  if (has_deletions) {
    body.varuint(static_cast<std::uint32_t>(deleted.size()));
    std::uint32_t prev = 0;
    for (const std::uint32_t handle : deleted) {
      body.varuint(handle - prev);
      prev = handle;
    }
  }
  if (!records.empty()) {
    body.varuint(static_cast<std::uint32_t>(records.size()));
    for (const auto& record : records) body.append(record);
  }

  detail::V2Writer frame;
  frame.u8(wire::v2::world_snapshot_opcode);
  frame.varuint(epoch);
  frame.varuint(tick);
  frame.varuint(input_ack);
  std::uint8_t frame_flags = 0;
  if (baseline) frame_flags |= v2_frame_baseline;
  if (has_view) frame_flags |= v2_frame_has_view;
  if (has_deletions) frame_flags |= v2_frame_has_deletions;
  if (!records.empty()) frame_flags |= v2_frame_has_entities;
  if (!commands.empty()) frame_flags |= v2_frame_has_commands;
  frame.u8(frame_flags);
  frame.varuint(static_cast<std::uint32_t>(body.bytes.size()));
  frame.append(body.bytes);
  frame.append(commands);

  // Commit the encoder state only after a successful build.
  state = std::move(next);
  state.epoch = epoch;
  state.tick = tick;
  out = frame.bytes;
  return true;
}

}  // namespace florr::client::world
