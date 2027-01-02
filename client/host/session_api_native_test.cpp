// Native tests for the session C ABI (client/host/session_api.h).

#include "session_api.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

#include "../wire/codec.hpp"
#include "../world/snapshot_v2_encoder.hpp"

namespace {

using namespace florr::client::wire;
using namespace florr::client::world;

int checks = 0;
int failures = 0;

#define CHECK(condition, label)                                             \
  do {                                                                      \
    ++checks;                                                               \
    if (!(condition)) {                                                     \
      ++failures;                                                           \
      std::printf("FAIL %s (line %d): %s\n", label, __LINE__, #condition); \
    }                                                                       \
  } while (0)

Codec::Table make_table(std::uint32_t seed, std::span<const unsigned> order) {
  Codec::Table table{};
  for (unsigned i = 0; i < table.size(); ++i) table[i] = static_cast<std::uint8_t>(i);
  std::uint32_t state = seed;
  for (unsigned i = 99; i > 0; --i) {
    std::swap(table[i], table[Codec::next(state) % (i + 1)]);
  }
  for (unsigned value : order) {
    const auto it = std::find(table.begin(), table.end(), value);
    std::iter_swap(it, table.begin() + value);
  }
  return table;
}

struct OuterTransform {
  std::uint32_t state = 0;
  Codec::Table table{};
  unsigned count_modulus = 1;
  std::vector<unsigned> reserved;

  std::vector<std::uint8_t> run(std::span<const std::uint8_t> plain) {
    std::vector<std::uint8_t> out(plain.begin(), plain.end());
    if (out.empty()) return {};
    if (std::find(reserved.begin(), reserved.end(), out[0]) != reserved.end()) return out;
    if (out[0] >= table.size()) return {};
    std::uint32_t candidate = state;
    const unsigned count = Codec::next(candidate) % count_modulus + 1;
    for (unsigned i = 0; i < count; ++i) out[0] = table[out[0]];
    std::array<std::uint8_t, Codec::body_key_bytes> key{};
    for (auto& byte : key) byte = static_cast<std::uint8_t>(Codec::next(candidate));
    for (std::size_t i = 1; i < out.size(); ++i) out[i] ^= key[i % Codec::body_key_bytes];
    state = candidate;
    return out;
  }
};

struct ServerEncoder {
  OuterTransform transform;
  ServerEncoder() {
    constexpr std::array<unsigned, 3> order{0, 64, 4};
    transform.state = Codec::client_rx_initial;
    transform.table = make_table(Codec::server_permutation_seed, order);
    transform.count_modulus = Codec::server_rounds_modulus;
    transform.reserved = {0, 4, 64};
  }
  std::vector<std::uint8_t> encode(std::span<const std::uint8_t> plain) {
    return transform.run(plain);
  }
};

void test_lifecycle_and_builders() {
  florr_session* session = florr_session_create();
  CHECK(session != nullptr, "create");
  if (session == nullptr) return;

  CHECK(florr_session_protocol_version(session) == 1, "initial protocol version");
  CHECK(florr_session_v2_active(session) == 0, "initial v2 inactive");
  CHECK(florr_session_connected(session) == 0, "initial disconnected");
  CHECK(florr_session_entity_count(session) == 0, "initial entity count");

  std::size_t size = 0;
  CHECK(florr_session_last_frame(session, &size) == nullptr && size == 0,
        "no frame before build");
  CHECK(florr_session_last_error(session) != nullptr &&
            std::strlen(florr_session_last_error(session)) == 0,
        "no error initially");

  CHECK(florr_session_build_hello(session, "bld", "acct") > 0, "hello size");
  const std::uint8_t* frame = florr_session_last_frame(session, &size);
  CHECK(frame != nullptr && size > 0, "hello frame readable");
  CHECK(florr_session_build_protocol_request(session) > 0, "protocol request size");
  CHECK(florr_session_last_frame(session, &size) != nullptr && size == 2,
        "protocol request frame size");

  CHECK(florr_session_build_resume(session, "tok") > 0, "resume size");
  CHECK(florr_session_build_world_receipt(session, 3, 7) > 0, "world receipt size");
  CHECK(florr_session_build_input(session, 3, 5, 1, 0.5f, 100.0f, 0, 1.0f) > 0,
        "input size");
  CHECK(florr_session_build_ready(session, 3, 6, 1) > 0, "ready size");
  CHECK(florr_session_build_world_loaded(session, 3, 7, "Garden") > 0,
        "world loaded size");
  const std::uint8_t ready_payload[] = {1};
  CHECK(florr_session_build_request(session, 3, 8, 93, ready_payload,
                                    sizeof(ready_payload)) > 0,
        "generic request size");
  CHECK(florr_session_build_request(session, 3, 9, 93, nullptr, 0) > 0,
        "generic request empty payload");
  CHECK(florr_session_build_request(session, 3, 10, 93, nullptr, 1) == 0,
        "generic request rejects null payload with size");
  CHECK(florr_session_build_request(nullptr, 3, 10, 93, ready_payload, 1) == 0,
        "generic request rejects null session");

  florr_session_destroy(session);
}

void test_receive_and_negotiation() {
  florr_session* session = florr_session_create();
  CHECK(session != nullptr, "create for receive");
  if (session == nullptr) return;

  // Invalid frame is rejected and leaves state untouched.
  const std::uint8_t garbage[] = {0xff, 0xff};
  CHECK(florr_session_receive(session, garbage, sizeof(garbage), nullptr, nullptr,
                              nullptr, nullptr) == 0,
        "garbage frame rejected");
  CHECK(florr_session_last_error(session) != nullptr &&
            std::strlen(florr_session_last_error(session)) > 0,
        "error text after garbage");

  ServerEncoder server;
  std::uint8_t kind = 0;
  std::uint8_t opcode = 0;
  std::uint32_t epoch = 0;
  std::uint32_t tick = 0;

  const auto token = server.encode(std::vector<std::uint8_t>{3, 't', 'o', 'k', 0});
  CHECK(florr_session_receive(session, token.data(), token.size(), &kind, &opcode,
                              &epoch, &tick) == 1,
        "token frame accepted");
  CHECK(kind == FLORR_SESSION_EVENT_TOKEN && opcode == 3, "token event");
  CHECK(florr_session_last_error(session) != nullptr &&
            std::strlen(florr_session_last_error(session)) == 0,
        "error cleared after valid frame");
  CHECK(florr_session_connected(session) == 1, "connected after token");

  const auto ack = server.encode(std::vector<std::uint8_t>{6, 2});
  CHECK(florr_session_receive(session, ack.data(), ack.size(), &kind, &opcode,
                              &epoch, &tick) == 1,
        "protocol ack accepted");
  CHECK(kind == FLORR_SESSION_EVENT_PROTOCOL_ACK && opcode == 6, "ack event");
  CHECK(florr_session_protocol_version(session) == 2 && florr_session_v2_active(session) == 1,
        "v2 active after ack");

  const auto disconnect = server.encode(std::vector<std::uint8_t>{0, 4});
  CHECK(florr_session_receive(session, disconnect.data(), disconnect.size(), &kind,
                              &opcode, &epoch, &tick) == 1,
        "disconnect accepted");
  CHECK(kind == FLORR_SESSION_EVENT_DISCONNECT && opcode == 0, "disconnect event");
  CHECK(florr_session_connected(session) == 0, "disconnected after frame");

  florr_session_destroy(session);
}

void test_v2_world_frame_through_abi() {
  florr_session* session = florr_session_create();
  CHECK(session != nullptr, "create for v2 world");
  if (session == nullptr) return;

  ServerEncoder server;
  std::uint8_t kind = 0;
  std::uint8_t opcode = 0;
  std::uint32_t epoch = 0;
  std::uint32_t tick = 0;

  const auto ack = server.encode(std::vector<std::uint8_t>{6, 2});
  CHECK(florr_session_receive(session, ack.data(), ack.size(), &kind, &opcode, &epoch,
                              &tick) == 1,
        "v2 ack accepted");

  V2EncoderState encoder;
  std::vector<std::uint8_t> frame;
  std::string error;

  V2EncodeView view;
  view.present = true;
  view.camera_absolute = true;
  view.has_camera_x = view.has_camera_y = true;
  view.camera_x_q4 = 16;
  view.camera_y_q4 = -16;
  view.has_zoom = true;
  view.zoom_q12 = 4096;
  view.has_view_flags = true;
  view.view_flags = 0;
  view.has_follow = true;
  view.follow = 1;
  view.has_split = true;

  V2EncodeEntity entity;
  entity.handle = 1;
  entity.is_new = true;
  entity.radius = 10.0f;
  entity.qx = 8;
  entity.qy = 16;
  entity.angle = 0;
  entity.parent = 0;
  entity.fields = {{1, std::vector<std::uint8_t>{200}}};

  CHECK(encode_world_snapshot_v2(encoder, 9, 0, 0, true, {}, view, {entity}, {}, frame,
                                 error),
        "v2 world frame encodes");
  const auto wire = server.encode(frame);
  CHECK(florr_session_receive(session, wire.data(), wire.size(), &kind, &opcode, &epoch,
                              &tick) == 1,
        "v2 world frame accepted");
  CHECK(kind == FLORR_SESSION_EVENT_WORLD_V2 && opcode == 7 && epoch == 9 && tick == 0,
        "v2 world event fields");
  CHECK(florr_session_entity_count(session) == 2, "v2 world entities counted");
  CHECK(florr_session_v2_active(session) == 1, "v2 still active");
  CHECK(florr_session_last_error(session) != nullptr &&
            std::strlen(florr_session_last_error(session)) == 0,
        "no error after v2 world frame");

  // Truncated v2 frame is rejected and records an error.
  const auto next_wire = server.encode(frame);
  std::vector<std::uint8_t> bad(next_wire.begin(), next_wire.end() - 1);
  CHECK(florr_session_receive(session, bad.data(), bad.size(), &kind, &opcode, &epoch,
                              &tick) == 0,
        "truncated v2 world frame rejected");
  CHECK(florr_session_last_error(session) != nullptr &&
            std::strlen(florr_session_last_error(session)) > 0,
        "v2 world error recorded");

  florr_session_destroy(session);
}

}  // namespace

int main() {
  test_lifecycle_and_builders();
  test_receive_and_negotiation();
  test_v2_world_frame_through_abi();
  std::printf("session api test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
