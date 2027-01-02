// Native unit test for client/world/snapshot_v2.hpp and the v1 additions for
// fields 7 (player skin) and 48 (view split list).
//
// Frames are built by hand from the rules in
// docs/client/protocol-v2-bandwidth.md; this is a specification test.

#include "snapshot_v2.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <span>
#include <string>
#include <vector>

namespace {

using florr::client::wire::rotl32;
using namespace florr::client::world;

int checks = 0;
int failures = 0;

#define CHECK(condition, message)                                              \
  do {                                                                         \
    ++checks;                                                                  \
    if (!(condition)) {                                                        \
      ++failures;                                                              \
      std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, message);           \
    }                                                                          \
  } while (0)

struct Writer {
  std::vector<std::uint8_t> bytes;

  void u8(std::uint8_t value) { bytes.push_back(value); }
  void u16(std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xff));
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
  }
  void raw_u32(std::uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
  }
  void typed_u32(std::uint32_t value) { raw_u32(rotl32(value, 17)); }
  void f32(float value) { raw_u32(std::bit_cast<std::uint32_t>(value)); }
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

std::vector<std::uint8_t> make_frame(std::uint32_t epoch, std::uint32_t tick,
                                     std::uint32_t input_ack, std::uint8_t flags,
                                     const Writer& body,
                                     const std::vector<std::uint8_t>& commands = {}) {
  Writer frame;
  frame.u8(florr::client::wire::v2::world_snapshot_opcode);
  frame.varuint(epoch);
  frame.varuint(tick);
  frame.varuint(input_ack);
  frame.u8(flags);
  frame.varuint(static_cast<std::uint32_t>(body.bytes.size()));
  frame.append(body.bytes);
  frame.append(commands);
  return frame.bytes;
}

void append_new_entity(Writer& body, std::uint32_t handle_delta, float radius,
                       std::int32_t x_q4, std::int32_t y_q4, std::uint16_t angle,
                       std::uint32_t parent, std::uint8_t extra_flags = 0) {
  body.varuint(handle_delta);
  body.u8(static_cast<std::uint8_t>(v2_record_is_new | extra_flags));
  body.u8(0);  // radius_flags
  body.f32(radius);
  body.svarint(x_q4);
  body.svarint(y_q4);
  body.varuint(parent);
  body.u16(angle);
}

void test_quantization() {
  std::int32_t q = 0;
  CHECK(position_to_q4(1.5f, q) && q == 24, "q4 positive");
  CHECK(q4_to_position(24) == 1.5f, "q4 back");
  CHECK(position_to_q4(-0.0625f, q) && q == -1, "q4 negative");
  CHECK(q4_to_position(-1) == -0.0625f, "q4 negative back");
  CHECK(position_to_q4(std::numeric_limits<float>::quiet_NaN(), q) == false, "q4 NaN");
  CHECK(position_to_q4(std::numeric_limits<float>::infinity(), q) == false, "q4 inf");
  CHECK(position_to_q4(1.0e10f, q) == false, "q4 overflow");

  std::uint32_t zoom = 0;
  CHECK(zoom_to_q12(1.0f, zoom) && zoom == 4096, "zoom q12");
  CHECK(q12_to_zoom(4096) == 1.0f, "zoom q12 back");
  CHECK(zoom_to_q12(-1.0f, zoom) == false, "zoom negative rejected");
  CHECK(zoom_to_q12(1.0e10f, zoom) == false, "zoom overflow rejected");

  CHECK(zigzag_encode(0) == 0 && zigzag_decode(0) == 0, "zigzag 0");
  CHECK(zigzag_encode(1) == 2 && zigzag_decode(2) == 1, "zigzag 1");
  CHECK(zigzag_encode(-1) == 1 && zigzag_decode(1) == -1, "zigzag -1");
  CHECK(zigzag_encode(std::numeric_limits<std::int32_t>::max()) == 0xfffffffeu &&
            zigzag_decode(0xfffffffeu) == std::numeric_limits<std::int32_t>::max(),
        "zigzag max");
  CHECK(zigzag_encode(std::numeric_limits<std::int32_t>::min()) == 0xffffffffu &&
            zigzag_decode(0xffffffffu) == std::numeric_limits<std::int32_t>::min(),
        "zigzag min");
}

void test_decode_new_entity() {
  Writer body;
  body.varuint(1);
  append_new_entity(body, 1, 25.0f, 16, -32, 0x4000, 0);
  const auto frame = make_frame(1, 2, 3, v2_frame_baseline | v2_frame_has_entities, body);

  V2WorldFrame decoded;
  std::string error;
  CHECK(decode_world_snapshot_v2(frame, decoded, error), "decode new entity frame");
  CHECK(decoded.epoch == 1 && decoded.tick == 2 && decoded.input_ack == 3, "header values");
  CHECK(decoded.baseline && decoded.has_entities && !decoded.has_view && !decoded.has_commands,
        "frame flags");
  CHECK(decoded.entities.size() == 1, "one entity");
  if (decoded.entities.size() == 1) {
    const V2EntityRecord& record = decoded.entities[0];
    CHECK(record.handle == 1 && record.is_new && !record.has_transform && !record.arriving,
          "record flags");
    CHECK(record.radius == 25.0f && record.radius_flags == 0, "record radius");
    CHECK(record.x_q4 == 16 && record.y_q4 == -32, "record q4");
    CHECK(record.angle == 0x4000 && record.parent == 0, "record angle/parent");
    CHECK(q4_to_position(record.x_q4) == 1.0f && q4_to_position(record.y_q4) == -2.0f,
          "record position floats");
  }

  EntityStore store;
  store.upsert(99).health.health = 1;
  CHECK(apply_world_snapshot_v2(decoded, store, error), "apply new entity");
  CHECK(store.size() == 1 && store.find(99) == nullptr, "baseline clears previous entities");
  const EntityState* entity = store.find(1);
  CHECK(entity != nullptr, "entity 1 present");
  if (entity != nullptr) {
    CHECK(entity->radius.radius == 25.0f && entity->radius.flags == 0, "applied radius");
    CHECK(entity->transform.qx == 16 && entity->transform.qy == -32, "applied q4");
    CHECK(std::fabs(entity->transform.x - 1.0f) < 1e-6f &&
              std::fabs(entity->transform.y + 2.0f) < 1e-6f,
          "applied position");
    CHECK(entity->transform.angle == 0x4000 && entity->transform.parent == 0,
          "applied angle/parent");
    CHECK(entity->has_component(4) && entity->has_component(7), "applied components");
    CHECK(!entity->arriving, "not arriving");
  }
}

void test_delta_transform_and_angle_wrap() {
  EntityStore store;

  Writer first_body;
  first_body.varuint(1);
  append_new_entity(first_body, 1, 25.0f, 16, -32, 0x4000, 0);
  const auto first = make_frame(1, 1, 0, v2_frame_baseline | v2_frame_has_entities, first_body);
  V2WorldFrame decoded;
  std::string error;
  CHECK(decode_world_snapshot_v2(first, decoded, error) &&
            apply_world_snapshot_v2(decoded, store, error),
        "first frame applies");

  Writer body;
  body.varuint(1);  // one entity
  body.varuint(1);  // handle delta
  body.u8(v2_record_has_transform | v2_record_has_angle | v2_record_has_parent);
  body.svarint(8);       // dx_q4
  body.svarint(16);      // dy_q4
  body.svarint(-16384);  // angle delta
  body.varuint(32770);   // parent (view handle)
  const auto frame = make_frame(1, 2, 0, v2_frame_has_entities, body);
  CHECK(decode_world_snapshot_v2(frame, decoded, error), "decode delta frame");
  CHECK(decoded.entities.size() == 1, "delta has one entity");
  if (decoded.entities.size() == 1) {
    const V2EntityRecord& record = decoded.entities[0];
    CHECK(record.has_transform && record.has_angle && !record.angle_absolute, "delta flags");
    CHECK(record.x_q4 == 8 && record.y_q4 == 16 && record.angle_delta == -16384 &&
              record.parent == 32770,
          "delta values");
  }
  CHECK(apply_world_snapshot_v2(decoded, store, error), "apply delta frame");
  const EntityState* entity = store.find(1);
  CHECK(entity != nullptr, "delta entity present");
  if (entity != nullptr) {
    CHECK(entity->transform.qx == 24 && entity->transform.qy == -16, "delta q4 applied");
    CHECK(std::fabs(entity->transform.x - 1.5f) < 1e-6f &&
              std::fabs(entity->transform.y + 1.0f) < 1e-6f,
          "delta floats applied");
    CHECK(entity->transform.angle == 0, "angle wrapped");
    CHECK(entity->transform.parent == 32770, "parent updated");
  }

  // Absolute transform with absolute angle.
  Writer absolute_body;
  absolute_body.varuint(1);
  absolute_body.varuint(1);
  absolute_body.u8(v2_record_has_transform | v2_record_absolute | v2_record_has_angle |
                   v2_record_angle_absolute);
  absolute_body.svarint(-16);
  absolute_body.svarint(32);
  absolute_body.u16(0x8000);
  const auto absolute =
      make_frame(1, 3, 0, v2_frame_has_entities, absolute_body);
  CHECK(decode_world_snapshot_v2(absolute, decoded, error) &&
            apply_world_snapshot_v2(decoded, store, error),
        "absolute frame applies");
  entity = store.find(1);
  if (entity != nullptr) {
    CHECK(entity->transform.qx == -16 && entity->transform.qy == 32, "absolute q4");
    CHECK(std::fabs(entity->transform.x + 1.0f) < 1e-6f &&
              std::fabs(entity->transform.y - 2.0f) < 1e-6f,
          "absolute floats");
    CHECK(entity->transform.angle == 0x8000 && entity->transform.parent == 32770,
          "absolute angle/parent");
  }
}

void test_view_block() {
  Writer body;
  body.u8(v2_view_camera_absolute | v2_view_camera_x | v2_view_camera_y | v2_view_zoom |
          v2_view_flags | v2_view_follow | v2_view_split);
  body.svarint(320);
  body.svarint(-480);
  body.varuint(6144);
  body.u8(5);
  body.varuint(1);
  body.varuint(2);
  body.svarint(1);
  body.svarint(32767);
  const auto frame = make_frame(2, 5, 4, v2_frame_has_view, body);

  V2WorldFrame decoded;
  std::string error;
  CHECK(decode_world_snapshot_v2(frame, decoded, error), "decode view frame");
  CHECK(decoded.has_view && decoded.view.camera_absolute, "view flags decoded");
  CHECK(decoded.view.camera_x_q4 == 320 && decoded.view.camera_y_q4 == -480, "view camera q4");
  CHECK(decoded.view.zoom_q12 == 6144 && decoded.view.view_flags == 5 && decoded.view.follow == 1,
        "view zoom/flags/follow");
  CHECK(decoded.view.split_handles.size() == 2 && decoded.view.split_handles[0] == 1 &&
            decoded.view.split_handles[1] == 32768,
        "view split handles");

  EntityStore store;
  CHECK(apply_world_snapshot_v2(decoded, store, error), "apply view frame");
  const EntityState* view = store.find(v2_view_handle);
  CHECK(view != nullptr && view->has_component(13), "view entity installed");
  if (view != nullptr) {
    CHECK(view->view.camera_initialized, "camera initialized");
    CHECK(view->view.camera_qx == 320 && view->view.camera_qy == -480, "view camera q4 applied");
    CHECK(std::fabs(view->view.camera_x - 20.0f) < 1e-6f &&
              std::fabs(view->view.camera_y + 30.0f) < 1e-6f,
          "view camera floats");
    CHECK(std::fabs(view->view.zoom - 1.5f) < 1e-6f && view->view.flags == 5 &&
              view->view.follow == 1,
          "view zoom/flags/follow applied");
    CHECK(view->view.split_handles.size() == 2 && view->view.split_handles[1] == 32768,
          "view split applied");
  }

  // Relative camera delta.
  Writer delta;
  delta.u8(v2_view_camera_x);
  delta.svarint(-64);
  const auto relative = make_frame(2, 6, 0, v2_frame_has_view, delta);
  CHECK(decode_world_snapshot_v2(relative, decoded, error) &&
            apply_world_snapshot_v2(decoded, store, error),
        "relative camera applies");
  view = store.find(v2_view_handle);
  if (view != nullptr) {
    CHECK(view->view.camera_qx == 256 && view->view.camera_qy == -480, "relative camera q4");
    CHECK(std::fabs(view->view.camera_x - 16.0f) < 1e-6f &&
              std::fabs(view->view.camera_y + 30.0f) < 1e-6f,
          "relative camera floats");
  }
}

void test_commands_and_rejections() {
  V2WorldFrame decoded;
  std::string error;

  // Commands tail.
  {
    Writer body;
    const std::vector<std::uint8_t> commands = {78, 1, 2};
    const auto frame = make_frame(1, 1, 0, v2_frame_has_commands, body, commands);
    CHECK(decode_world_snapshot_v2(frame, decoded, error), "decode commands frame");
    CHECK(decoded.has_commands && decoded.commands.size() == 3 && decoded.commands[0] == 78,
          "commands span");
  }

  // Empty frame and wrong opcode.
  CHECK(!decode_world_snapshot_v2(std::span<const std::uint8_t>{}, decoded, error),
        "reject empty frame");
  {
    std::vector<std::uint8_t> bad = {1, 0, 0, 0, 0, 0};
    CHECK(!decode_world_snapshot_v2(bad, decoded, error), "reject wrong opcode");
  }

  // Reserved frame flag.
  {
    Writer frame;
    frame.u8(7);
    frame.varuint(0);
    frame.varuint(0);
    frame.varuint(0);
    frame.u8(0x20);
    frame.varuint(0);
    CHECK(!decode_world_snapshot_v2(frame.bytes, decoded, error), "reject reserved frame flag");
  }

  // Truncated body.
  {
    std::vector<std::uint8_t> frame = {7, 0, 0, 0, 0, 2, 0};
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject truncated body");
  }

  // Trailing body bytes and trailing frame bytes without commands flag.
  {
    Writer body;
    body.u8(0);
    const auto frame = make_frame(0, 0, 0, 0, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject trailing body byte");
  }
  {
    Writer body;
    auto frame = make_frame(0, 0, 0, 0, body);
    frame.push_back(0);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject trailing frame byte");
  }

  // Handle deltas: zero and view handle.
  {
    Writer body;
    body.varuint(1);
    body.varuint(0);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject zero handle delta");
  }
  {
    Writer body;
    body.varuint(1);
    body.varuint(32770);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject view handle as entity");
  }

  // Deletion deltas: zero and view handle.
  {
    Writer body;
    body.varuint(1);
    body.varuint(0);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_deletions, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject zero deletion delta");
  }
  {
    Writer body;
    body.varuint(1);
    body.varuint(32770);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_deletions, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject view handle deletion");
  }

  // Unknown field id and transform fields in the field list.
  {
    Writer body;
    body.varuint(1);
    append_new_entity(body, 1, 25.0f, 0, 0, 0, 0, v2_record_has_fields);
    body.varuint(999 ^ tag_xor);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject unknown field id");
  }
  {
    Writer body;
    body.varuint(1);
    append_new_entity(body, 1, 25.0f, 0, 0, 0, 0, v2_record_has_fields);
    body.varuint(29 ^ tag_xor);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject transform field 29");
  }

  // Invalid flag combinations.
  {
    Writer body;
    body.varuint(1);
    body.varuint(1);
    body.u8(v2_record_is_new | v2_record_has_transform);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject new with transform");
  }
  {
    Writer body;
    body.varuint(1);
    body.varuint(1);
    body.u8(v2_record_arriving);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject arriving without new");
  }
  {
    Writer body;
    body.varuint(1);
    body.varuint(1);
    body.u8(v2_record_has_transform | v2_record_angle_absolute);
    body.svarint(0);
    body.svarint(0);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject angle absolute without angle");
  }
  {
    Writer body;
    body.u8(v2_view_camera_absolute | v2_view_camera_x);
    body.svarint(0);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_view, body);
    CHECK(!decode_world_snapshot_v2(frame, decoded, error), "reject absolute camera with one axis");
  }

  // Relative camera before any absolute camera.
  {
    Writer body;
    body.u8(v2_view_camera_x);
    body.svarint(16);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_view, body);
    EntityStore store;
    CHECK(decode_world_snapshot_v2(frame, decoded, error), "relative camera decodes");
    CHECK(!apply_world_snapshot_v2(decoded, store, error),
          "reject relative camera before absolute");
  }

  // Transform on an entity that never received component 7.
  {
    Writer body;
    body.varuint(1);
    body.varuint(1);
    body.u8(v2_record_has_transform);
    body.svarint(0);
    body.svarint(0);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    EntityStore store;
    CHECK(decode_world_snapshot_v2(frame, decoded, error), "orphan transform decodes");
    CHECK(!apply_world_snapshot_v2(decoded, store, error),
          "reject transform without component 7");
  }

  // Fields on a new entity: one u8 (health) and one f32 (radius).
  {
    Writer body;
    body.varuint(1);
    append_new_entity(body, 1, 25.0f, 0, 0, 0, 0, v2_record_has_fields);
    body.varuint(1 ^ tag_xor);
    body.u8(77);
    body.varuint((20 - 1) ^ tag_xor);
    body.f32(30.0f);
    body.varuint(tag_end);
    const auto frame = make_frame(0, 0, 0, v2_frame_has_entities, body);
    EntityStore store;
    CHECK(decode_world_snapshot_v2(frame, decoded, error) &&
              apply_world_snapshot_v2(decoded, store, error),
          "sparse fields on new entity apply");
    const EntityState* entity = store.find(1);
    CHECK(entity != nullptr && entity->health.health == 77 && entity->radius.radius == 30.0f,
          "sparse field values");
    if (entity != nullptr) {
      CHECK(entity->has_component(1) && entity->has_component(4), "sparse field components");
    }
  }
}

void test_v1_field_7_and_48() {
  // A v1 sparse entity with the two fields the v1 decoder used to reject.
  Writer block;
  block.varuint(0);  // deletion count
  block.u8(0);       // deletion prefix
  block.u8(0);       // entity prefix
  block.typed_u32(1);
  block.u8(203 ^ 64);  // sparse header with skipped component list
  block.varuint(7 ^ tag_xor);
  block.u8(3);
  block.varuint((48 - 7) ^ tag_xor);
  block.varuint(2);  // split count
  block.varuint(1 ^ tag_xor);
  block.typed_u32(1);
  block.varuint(1 ^ tag_xor);
  block.typed_u32(2);
  block.varuint(tag_end);
  block.varuint(tag_end);
  block.typed_u32(0);  // zero handle terminator

  Writer frame;
  frame.u8(1);
  frame.varuint(1);
  frame.varuint(2);
  frame.varuint(3);
  frame.varuint(static_cast<std::uint32_t>(block.bytes.size()));
  frame.append(block.bytes);
  frame.u8(0);
  frame.u8(0);

  WorldSnapshot snapshot;
  CHECK(decode_world_snapshot(frame.bytes, snapshot), "v1 decodes fields 7 and 48");
  CHECK(snapshot.entities.size() == 1, "v1 one entity");
  if (snapshot.entities.size() != 1) return;
  const SnapshotEntity& entity = snapshot.entities[0];
  CHECK(entity.fields.size() == 2, "v1 two fields");
  if (entity.fields.size() == 2) {
    CHECK(entity.fields[0].id == 7 && entity.fields[0].type == FieldType::u8 &&
              entity.fields[0].payload.size() == 1 && entity.fields[0].payload[0] == 3,
          "v1 field 7 decoded");
    CHECK(entity.fields[1].id == 48 && entity.fields[1].type == FieldType::view_split,
          "v1 field 48 decoded");
  }

  EntityStore store;
  std::string error;
  CHECK(apply_world_snapshot(snapshot, store, error), "v1 apply with fields 7 and 48");
  const EntityState* installed = store.find(1);
  CHECK(installed != nullptr, "v1 entity installed");
  if (installed != nullptr) {
    CHECK(installed->player.flower_skin == 3 && installed->has_component(2),
          "v1 flower skin installed");
    CHECK(installed->view.split_handles.size() == 2 && installed->view.split_handles[0] == 1 &&
              installed->view.split_handles[1] == 2 && installed->has_component(13),
          "v1 split handles installed");
  }

  // Size comparison: v1 sparse transform record vs v2 transform record.
  Writer v1_record;
  v1_record.typed_u32(1);
  v1_record.u8(203);
  v1_record.varuint(7 ^ tag_xor);
  v1_record.varuint(tag_end);
  v1_record.varuint(29 ^ tag_xor);
  v1_record.f32(1.5f);
  v1_record.varuint((30 - 29) ^ tag_xor);
  v1_record.f32(-2.0f);
  v1_record.varuint((32 - 30) ^ tag_xor);
  v1_record.u16(0x4000);
  v1_record.varuint(tag_end);

  Writer body;
  body.varuint(1);
  body.varuint(1);
  body.u8(v2_record_has_transform | v2_record_has_angle | v2_record_angle_absolute);
  body.svarint(24);
  body.svarint(-32);
  body.u16(0x4000);
  const auto v2_frame = make_frame(1, 2, 0, v2_frame_has_entities, body);
  V2WorldFrame decoded;
  CHECK(decode_world_snapshot_v2(v2_frame, decoded, error), "v2 transform record decodes");
  CHECK(decoded.entities.size() == 1, "v2 one entity");
  if (decoded.entities.size() == 1) {
    CHECK(decoded.entities[0].raw.size() < v1_record.bytes.size(),
          "v2 transform record smaller than v1 sparse record");
  }
}

}  // namespace

int main() {
  test_quantization();
  test_decode_new_entity();
  test_delta_transform_and_angle_wrap();
  test_view_block();
  test_commands_and_rejections();
  test_v1_field_7_and_48();
  std::printf("snapshot v2 test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
