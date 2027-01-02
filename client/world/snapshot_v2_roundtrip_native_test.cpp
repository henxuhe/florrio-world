// Roundtrip verification of protocol v2: encode intended world states with the
// reference encoder, decode and apply with snapshot_v2.hpp, compare with the
// intended state, and compare record sizes against the v1 wire layout.

#include "snapshot_v2_encoder.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace {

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

std::vector<std::uint8_t> u8_payload(std::uint8_t value) { return {value}; }

std::vector<std::uint8_t> f32_payload(float value) {
  std::uint32_t raw = 0;
  std::memcpy(&raw, &value, sizeof(raw));
  std::vector<std::uint8_t> bytes(4);
  for (int i = 0; i < 4; ++i) bytes[i] = static_cast<std::uint8_t>(raw >> (8 * i));
  return bytes;
}

struct Harness {
  V2EncoderState encoder;
  EntityStore store;
  std::uint32_t tick = 0;

  bool send(bool baseline, const std::vector<std::uint32_t>& deleted, const V2EncodeView& view,
            const std::vector<V2EncodeEntity>& entities, std::vector<std::uint8_t>& frame,
            V2WorldFrame& decoded, const std::vector<std::uint8_t>& commands = {}) {
    std::string error;
    if (!encode_world_snapshot_v2(encoder, 7, tick++, 0, baseline, deleted, view, entities,
                                  commands, frame, error)) {
      std::fprintf(stderr, "encode error: %s\n", error.c_str());
      return false;
    }
    if (!decode_world_snapshot_v2(frame, decoded, error)) {
      std::fprintf(stderr, "decode error: %s\n", error.c_str());
      return false;
    }
    if (!apply_world_snapshot_v2(decoded, store, error)) {
      std::fprintf(stderr, "apply error: %s\n", error.c_str());
      return false;
    }
    return true;
  }
};

void test_roundtrip_and_savings() {
  Harness h;
  std::vector<std::uint8_t> f1, f2, f3, f4, f5;
  V2WorldFrame d1, d2, d3, d4, d5;

  // ---- frame 1: baseline, absolute view, two new entities ---------------
  V2EncodeView view1;
  view1.present = true;
  view1.camera_absolute = true;
  view1.has_camera_x = view1.has_camera_y = true;
  view1.camera_x_q4 = 0;
  view1.camera_y_q4 = 0;
  view1.has_zoom = true;
  view1.zoom_q12 = 4096;  // 1.0
  view1.has_view_flags = true;
  view1.view_flags = 0;
  view1.has_follow = true;
  view1.follow = 1;
  view1.has_split = true;
  view1.split_handles = {};

  V2EncodeEntity e1;
  e1.handle = 1;
  e1.is_new = true;
  e1.radius = 25.0f;
  e1.qx = 24;   // 1.5
  e1.qy = -32;  // -2.0
  e1.angle = 0x4000;
  e1.parent = 0;
  e1.fields = {{1, u8_payload(100)}, {7, u8_payload(3)}};
  V2EncodeEntity e2;
  e2.handle = 100;
  e2.is_new = true;
  e2.radius = 5.0f;
  e2.qx = 8;  // 0.5
  e2.qy = 4;  // 0.25
  e2.angle = 0;
  e2.parent = 0;

  CHECK(h.send(true, {}, view1, {e1, e2}, f1, d1), "frame1 roundtrips");
  CHECK(d1.baseline && d1.has_view && d1.has_entities && !d1.has_deletions, "frame1 flags");
  CHECK(d1.entities.size() == 2, "frame1 two entities");
  CHECK(h.store.size() == 3, "frame1 store: view + 2 entities");

  const EntityState* p1 = h.store.find(1);
  CHECK(p1 != nullptr, "player present");
  if (p1 != nullptr) {
    CHECK(p1->radius.radius == 25.0f && p1->transform.qx == 24 && p1->transform.qy == -32,
          "player geometry");
    CHECK(p1->transform.x == 1.5f && p1->transform.y == -2.0f, "player floats");
    CHECK(p1->transform.angle == 0x4000 && p1->transform.parent == 0, "player angle/parent");
    CHECK(p1->health.health == 100 && p1->player.flower_skin == 3, "player fields");
    CHECK(p1->has_component(1) && p1->has_component(2) && p1->has_component(4) &&
              p1->has_component(7),
          "player components");
  }
  const EntityState* petal = h.store.find(100);
  CHECK(petal != nullptr && petal->radius.radius == 5.0f && petal->transform.qx == 8 &&
            petal->transform.qy == 4 && petal->transform.angle == 0 && !petal->arriving,
        "petal entity");
  const EntityState* view_state = h.store.find(v2_view_handle);
  CHECK(view_state != nullptr && view_state->view.camera_initialized &&
            view_state->view.camera_qx == 0 && view_state->view.camera_qy == 0 &&
            view_state->view.zoom == 1.0f && view_state->view.follow == 1 &&
            view_state->view.split_handles.empty(),
        "view state");

  // ---- frame 2: moving entities, camera delta, zoom, split --------------
  V2EncodeView view2;
  view2.present = true;
  view2.has_camera_x = true;
  view2.camera_x_q4 = 16;
  view2.has_camera_y = true;
  view2.camera_y_q4 = -8;
  view2.has_zoom = true;
  view2.zoom_q12 = 8192;  // 2.0
  view2.has_split = true;
  view2.split_handles = {100};

  V2EncodeEntity m1;
  m1.handle = 1;
  m1.qx = 32;
  m1.qy = -32;
  m1.angle = 0;
  m1.parent = 0;
  V2EncodeEntity m2;
  m2.handle = 100;
  m2.qx = 72;
  m2.qy = -60;
  m2.angle = 0x2000;
  m2.parent = 0;
  m2.fields = {{20, f32_payload(30.0f)}};

  CHECK(h.send(false, {}, view2, {m1, m2}, f2, d2), "frame2 roundtrips");
  CHECK(d2.has_view && d2.has_entities && !d2.baseline, "frame2 flags");
  CHECK(d2.entities.size() == 2, "frame2 two records");
  p1 = h.store.find(1);
  CHECK(p1 != nullptr && p1->transform.qx == 32 && p1->transform.qy == -32 &&
            p1->transform.x == 2.0f && p1->transform.y == -2.0f && p1->transform.angle == 0,
        "player moved");
  petal = h.store.find(100);
  CHECK(petal != nullptr && petal->transform.qx == 72 && petal->transform.qy == -60 &&
            petal->transform.angle == 0x2000 && petal->radius.radius == 30.0f,
        "petal moved and radius updated");
  view_state = h.store.find(v2_view_handle);
  CHECK(view_state != nullptr && view_state->view.camera_qx == 16 &&
            view_state->view.camera_qy == -8 && view_state->view.camera_x == 1.0f &&
            view_state->view.camera_y == -0.5f && view_state->view.zoom == 2.0f &&
            view_state->view.split_handles.size() == 1 &&
            view_state->view.split_handles[0] == 100,
        "view updated");
  CHECK(h.store.size() == 3, "frame2 store size");

  // Record sizes against the v1 wire layout (docs/protocol/projection.md):
  // v1 sparse transform record = 21 bytes, v1 full entity record = 27 bytes.
  std::size_t v2_move_record = 0;
  if (!d2.entities.empty() && d2.entities[0].handle == 1) v2_move_record = d2.entities[0].raw.size();
  std::size_t v2_new_record = 0;
  if (!d1.entities.empty() && d1.entities[0].handle == 1) v2_new_record = d1.entities[0].raw.size();
  CHECK(v2_move_record > 0 && v2_move_record < 21, "v2 move record smaller than v1 21 bytes");
  CHECK(v2_new_record > 0 && v2_new_record < 27, "v2 new record smaller than v1 27 bytes");

  // ---- frame 3: deletion, fields-only update, new arriving entity -------
  V2EncodeView view3;
  view3.present = true;
  view3.has_camera_x = true;
  view3.camera_x_q4 = 80;

  V2EncodeEntity u1;
  u1.handle = 1;
  u1.qx = 32;
  u1.qy = -32;
  u1.angle = 0;
  u1.parent = 0;
  u1.fields = {{1, u8_payload(50)}};
  V2EncodeEntity n200;
  n200.handle = 200;
  n200.is_new = true;
  n200.arriving = true;
  n200.radius = 10.0f;
  n200.qx = 160;  // 10.0
  n200.qy = -80;  // -5.0
  n200.angle = 0x1000;
  n200.parent = 0;

  CHECK(h.send(false, {100}, view3, {u1, n200}, f3, d3), "frame3 roundtrips");
  CHECK(d3.has_deletions && d3.deleted.size() == 1 && d3.deleted[0] == 100, "frame3 deletion");
  CHECK(h.store.size() == 3, "frame3 store: view + 1 + 200");
  CHECK(h.store.find(100) == nullptr, "petal deleted");
  p1 = h.store.find(1);
  CHECK(p1 != nullptr && p1->health.health == 50 && p1->transform.qx == 32,
        "player field-only update");
  const EntityState* spawned = h.store.find(200);
  CHECK(spawned != nullptr && spawned->radius.radius == 10.0f && spawned->transform.qx == 160 &&
            spawned->transform.qy == -80 && spawned->transform.angle == 0x1000 &&
            spawned->arriving && spawned->transform.x == 10.0f && spawned->transform.y == -5.0f,
        "spawned entity");
  view_state = h.store.find(v2_view_handle);
  CHECK(view_state != nullptr && view_state->view.camera_qx == 80 &&
            view_state->view.camera_qy == -8 && view_state->view.camera_x == 5.0f &&
            view_state->view.camera_y == -0.5f && view_state->view.zoom == 2.0f,
        "view camera_x delta only");

  // ---- frame 4: nothing changed -> empty frame --------------------------
  V2EncodeView view4;
  view4.present = true;
  CHECK(h.send(false, {}, view4, {}, f4, d4), "frame4 roundtrips");
  CHECK(d4.flags == 0 && d4.entities.empty() && d4.deleted.empty() && !d4.has_view,
        "frame4 empty");
  CHECK(h.store.size() == 3 && h.store.find(1) != nullptr && h.store.find(200) != nullptr,
        "frame4 store unchanged");

  // ---- frame 5: forced absolute transform -------------------------------
  V2EncodeEntity a1;
  a1.handle = 1;
  a1.force_absolute = true;
  a1.qx = 160;
  a1.qy = -80;
  a1.angle = 0x8000;
  a1.parent = 0;
  V2EncodeView view5;
  view5.present = true;
  CHECK(h.send(false, {}, view5, {a1}, f5, d5), "frame5 roundtrips");
  CHECK(d5.entities.size() == 1 && d5.entities[0].absolute && d5.entities[0].angle_absolute,
        "frame5 absolute flags");
  p1 = h.store.find(1);
  CHECK(p1 != nullptr && p1->transform.qx == 160 && p1->transform.qy == -80 &&
            p1->transform.x == 10.0f && p1->transform.y == -5.0f && p1->transform.angle == 0x8000,
        "frame5 absolute transform");

  std::printf(
      "snapshot v2 roundtrip ok: frames %zu/%zu/%zu/%zu/%zu bytes; "
      "v2 move record %zu B vs v1 21 B; v2 new record %zu B vs v1 27 B\n",
      f1.size(), f2.size(), f3.size(), f4.size(), f5.size(), v2_move_record, v2_new_record);
}

void test_commands_tail() {
  Harness h;
  V2EncodeEntity e;
  e.handle = 1;
  e.is_new = true;
  e.radius = 25.0f;
  e.qx = 0;
  e.qy = 0;
  e.angle = 0;
  e.parent = 0;
  V2EncodeView view;
  view.present = true;
  view.camera_absolute = true;
  view.has_camera_x = view.has_camera_y = true;
  const std::vector<std::uint8_t> commands = {78, 1, 2};
  std::vector<std::uint8_t> frame;
  V2WorldFrame decoded;
  CHECK(h.send(true, {}, view, {e}, frame, decoded, commands), "commands frame roundtrips");
  CHECK(decoded.has_commands && decoded.commands.size() == commands.size() &&
            decoded.commands[0] == 78 && decoded.commands[2] == 2,
        "commands tail preserved");
}

void test_encoder_rejections() {
  V2EncoderState state;
  std::vector<std::uint8_t> out;
  std::string error;

  V2EncodeView relative;
  relative.present = true;
  relative.has_camera_x = true;
  relative.camera_x_q4 = 16;
  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, false, {}, relative, {}, {}, out, error),
        "reject relative first view");

  V2EncodeView absolute;
  absolute.present = true;
  absolute.camera_absolute = true;
  absolute.has_camera_x = absolute.has_camera_y = true;

  V2EncodeEntity unknown;
  unknown.handle = 5;
  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, false, {}, absolute, {unknown}, {}, out, error),
        "reject unknown existing entity");

  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, false, {5, 3}, absolute, {}, {}, out, error),
        "reject unsorted deletions");

  V2EncodeEntity a;
  a.handle = 201;
  a.is_new = true;
  a.radius = 1.0f;
  V2EncodeEntity b;
  b.handle = 200;
  b.is_new = true;
  b.radius = 1.0f;
  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, true, {}, absolute, {a, b}, {}, out, error),
        "reject unsorted entities");

  V2EncodeEntity bad_handle;
  bad_handle.handle = v2_view_handle;
  bad_handle.is_new = true;
  bad_handle.radius = 1.0f;
  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, true, {}, absolute, {bad_handle}, {}, out, error),
        "reject view handle entity");

  V2EncodeEntity bad_field;
  bad_field.handle = 1;
  bad_field.is_new = true;
  bad_field.radius = 1.0f;
  bad_field.fields = {{29, {0}}};
  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, true, {}, absolute, {bad_field}, {}, out, error),
        "reject transform field in field list");

  V2EncodeEntity bad_order;
  bad_order.handle = 1;
  bad_order.is_new = true;
  bad_order.radius = 1.0f;
  bad_order.fields = {{7, {1}}, {1, {2}}};
  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, true, {}, absolute, {bad_order}, {}, out, error),
        "reject unsorted fields");

  V2EncodeEntity not_finite;
  not_finite.handle = 1;
  not_finite.is_new = true;
  not_finite.radius = std::numeric_limits<float>::quiet_NaN();
  CHECK(!encode_world_snapshot_v2(state, 0, 0, 0, true, {}, absolute, {not_finite}, {}, out, error),
        "reject non-finite radius");

  // A failed encode must not corrupt the encoder state: a fresh baseline works.
  V2EncodeEntity good;
  good.handle = 1;
  good.is_new = true;
  good.radius = 25.0f;
  CHECK(encode_world_snapshot_v2(state, 1, 0, 0, true, {}, absolute, {good}, {}, out, error),
        "encoder recovers after failures");
}

}  // namespace

int main() {
  test_roundtrip_and_savings();
  test_commands_tail();
  test_encoder_rejections();
  std::printf("snapshot v2 roundtrip test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
