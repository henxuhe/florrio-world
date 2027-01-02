// Native tests for the client session router (WorldSession): outer codec,
// server opcode dispatch, reliable command XOR, C->S builders, and v1/v2
// world snapshot application.

#include "world_session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

#include "../world/snapshot_v2_encoder.hpp"

namespace {

using namespace florr::client::wire;
using namespace florr::client::net;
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

Codec::Table invert_table(const Codec::Table& table) {
  Codec::Table inverse{};
  for (unsigned i = 0; i < table.size(); ++i) inverse[table[i]] = static_cast<std::uint8_t>(i);
  return inverse;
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

// Server -> client encoder (mirror of the original server side).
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
  std::vector<std::uint8_t> encode(std::initializer_list<std::uint8_t> plain) {
    return transform.run(std::span<const std::uint8_t>(plain.begin(), plain.size()));
  }
};

// Client -> server decoder used to check the builders in WorldSession.
struct ClientTxDecoder {
  OuterTransform transform;
  ClientTxDecoder() {
    constexpr std::array<unsigned, 6> order{3, 66, 64, 65, 67, 48};
    transform.state = Codec::client_tx_initial;
    transform.table = invert_table(make_table(Codec::client_permutation_seed, order));
    transform.count_modulus = Codec::client_rounds_modulus;
    transform.reserved = {3, 48, 64, 65, 66, 67};
  }
  std::vector<std::uint8_t> decode(std::span<const std::uint8_t> wire) {
    return transform.run(wire);
  }
};

std::vector<std::uint8_t> f32_bytes(float value) {
  std::uint32_t raw = 0;
  std::memcpy(&raw, &value, sizeof(raw));
  std::vector<std::uint8_t> bytes(4);
  for (int i = 0; i < 4; ++i) bytes[i] = static_cast<std::uint8_t>(raw >> (8 * i));
  return bytes;
}

std::vector<std::uint8_t> empty_v1_block() {
  std::vector<std::uint8_t> block;
  write_varuint(block, 0);
  block.push_back(0);
  block.push_back(0);
  const auto zero = encode_typed_u32(0);
  block.insert(block.end(), zero.begin(), zero.end());
  return block;
}

std::vector<std::uint8_t> sparse_v1_block() {
  std::vector<std::uint8_t> block;
  write_varuint(block, 0);  // deletion count
  block.push_back(0);       // reserved before deleted handles
  block.push_back(0);       // reserved after deleted handles
  const auto handle = encode_typed_u32(5);
  block.insert(block.end(), handle.begin(), handle.end());
  block.push_back(203);     // entity header xor mask, sparse, non-arriving
  write_varuint(block, 1);  // no components
  write_varuint(block, 0);  // field 1 tag: (1 - 0) ^ 1
  block.push_back(200);     // health
  write_varuint(block, 18); // field 20 tag: (20 - 1) ^ 1
  const auto radius = f32_bytes(3.5f);
  block.insert(block.end(), radius.begin(), radius.end());
  write_varuint(block, 1);  // field tag end
  const auto zero = encode_typed_u32(0);
  block.insert(block.end(), zero.begin(), zero.end());
  return block;
}

std::vector<std::uint8_t> make_v1_frame(std::uint32_t epoch, std::uint32_t tick,
                                        std::uint32_t ack,
                                        const std::vector<std::uint8_t>& block) {
  std::vector<std::uint8_t> frame = {1};
  write_varuint(frame, epoch);
  write_varuint(frame, tick);
  write_varuint(frame, ack);
  write_varuint(frame, static_cast<std::uint32_t>(block.size()));
  frame.insert(frame.end(), block.begin(), block.end());
  frame.push_back(0xaa);
  frame.push_back(0xbb);
  // v1 embedded-command terminator bytes.
  write_varuint(frame, 0);
  frame.push_back(0);
  frame.push_back(0);
  write_varuint(frame, 0);
  return frame;
}

std::vector<std::uint8_t> u8_payload(std::uint8_t value) { return {value}; }

void test_token_disconnect_unknown() {
  WorldSession session;
  ServerEncoder server;
  SessionEvent event;
  std::string error;

  std::vector<std::uint8_t> plain = {3, 't', 'o', 'k', 0};
  CHECK(session.receive_outer(server.encode(plain), event, error),
        "token frame accepted");
  CHECK(event.kind == SessionEventKind::token && event.opcode == 3 &&
            event.token == "tok",
        "token parsed");
  CHECK(session.connected() && session.connection_token() == "tok",
        "connection token tracked");

  plain = {0, 4};
  CHECK(session.receive_outer(server.encode(plain), event, error),
        "disconnect frame accepted");
  CHECK(event.kind == SessionEventKind::disconnect && event.reason == 4,
        "disconnect reason parsed");
  CHECK(!session.connected(), "disconnect clears connected flag");

  plain = {42, 1, 2};
  CHECK(session.receive_outer(server.encode(plain), event, error),
        "unknown opcode accepted");
  CHECK(event.kind == SessionEventKind::unknown && event.opcode == 42,
        "unknown opcode reported");

  plain = {0, 4, 5};
  CHECK(!session.receive_outer(server.encode(plain), event, error),
        "disconnect with trailing bytes rejected");
  CHECK(!error.empty(), "disconnect error message set");

  plain = {3, 'a', 'b'};
  CHECK(!session.receive_outer(server.encode(plain), event, error),
        "unterminated token rejected");

  CHECK(!session.receive_outer({}, event, error), "empty raw frame rejected");
}

void test_protocol_negotiation_and_builders() {
  WorldSession session;
  ServerEncoder server;
  ClientTxDecoder client_decoder;
  SessionEvent event;
  std::string error;

  // C->S guest hello: [48, build, account token, build] (48 is codec-reserved).
  const auto hello = session.build_hello("bld", "acct");
  const auto hello_plain = client_decoder.decode(hello);
  CHECK(hello_plain.size() == 1 + 4 + 5 + 4 && hello_plain[0] == 48,
        "hello frame shape");
  if (hello_plain.size() == 1 + 4 + 5 + 4) {
    std::span<const std::uint8_t> hello_rest(hello_plain.data() + 1,
                                             hello_plain.size() - 1);
    std::string first, account, second;
    CHECK(florr::client::net::detail::read_cstring(hello_rest, first) && first == "bld" &&
              florr::client::net::detail::read_cstring(hello_rest, account) && account == "acct" &&
              florr::client::net::detail::read_cstring(hello_rest, second) && second == "bld" &&
              hello_rest.empty(),
          "hello cstrings");
  }

  // C->S resume hello: [49, connection token cstring].
  const auto resume = session.build_resume("tok");
  const auto resume_plain = client_decoder.decode(resume);
  CHECK(resume_plain == std::vector<std::uint8_t>({49, 't', 'o', 'k', 0}),
        "resume hello bytes");

  // C->S protocol request: [50, 2].
  const auto request = session.build_protocol_request();
  CHECK(!request.empty(), "protocol request built");
  const auto request_plain = client_decoder.decode(request);
  CHECK(request_plain == std::vector<std::uint8_t>({50, 2}),
        "protocol request plain bytes");

  // S->C protocol ack: [6, accepted].
  CHECK(session.receive_outer(server.encode({6, 2}), event, error),
        "protocol ack v2 accepted");
  CHECK(event.kind == SessionEventKind::protocol_ack && event.accepted &&
            session.protocol_version() == 2 && session.v2_active(),
        "protocol v2 active");

  CHECK(session.receive_outer(server.encode({6, 1}), event, error),
        "protocol ack v1 accepted");
  CHECK(event.kind == SessionEventKind::protocol_ack && !event.accepted &&
            session.protocol_version() == 1 && !session.v2_active(),
        "protocol falls back to v1");

  CHECK(!session.receive_outer(server.encode({6, 2, 0}), event, error),
        "malformed protocol ack rejected");

  // C->S world receipt: [2, epoch, tick].
  const auto receipt = session.build_world_receipt(3, 9);
  CHECK(client_decoder.decode(receipt) == std::vector<std::uint8_t>({2, 3, 9}),
        "world receipt bytes");

  // C->S reliable request: [1, epoch, XOR(sequence, command, payload)].
  const std::vector<std::uint8_t> payload = {7, 8};
  const auto reliable = session.build_reliable_request(3, 5, 93, payload);
  const auto reliable_plain = client_decoder.decode(reliable);
  CHECK(!reliable_plain.empty() && reliable_plain[0] == 1,
        "reliable request opcode");
  if (reliable_plain.size() >= 2) {
    std::span<const std::uint8_t> rest(reliable_plain.data() + 1, reliable_plain.size() - 1);
    std::uint32_t epoch = 0;
    CHECK(read_varuint(rest, epoch) && epoch == 3, "reliable request epoch");
    std::vector<std::uint8_t> body(rest.begin(), rest.end());
    transform_reliable_body(body);
    ReliableFrame frame;
    CHECK(parse_reliable(body, frame), "reliable request body parses");
    CHECK(frame.sequence == 5 && frame.command == 93, "reliable request ids");
    CHECK(std::vector<std::uint8_t>(frame.payload.begin(), frame.payload.end()) == payload,
          "reliable request payload");
  }

  // C->S reliable receipt: [4, epoch, opaque].
  const auto reliable_receipt = session.build_reliable_receipt(3, 0x11);
  CHECK(client_decoder.decode(reliable_receipt) ==
            std::vector<std::uint8_t>({4, 3, 0x11}),
        "reliable receipt bytes");

  session.reset();
  CHECK(session.protocol_version() == 1 && !session.v2_active() &&
            session.entities().size() == 0 && !session.epoch_known() &&
            !session.tick_known(),
        "reset clears session state");
}

void test_reliable_commands() {
  WorldSession session;
  ServerEncoder server;
  SessionEvent event;
  std::string error;

  // identity command 91: command varuint + cstring text.
  std::vector<std::uint8_t> payload = {91, 'a', 'b', 'c', 0};
  std::vector<std::uint8_t> plain = {5};
  write_varuint(plain, 7);
  auto body = build_reliable(3, 91, payload);
  transform_reliable_body(body);
  plain.insert(plain.end(), body.begin(), body.end());
  CHECK(session.receive_outer(server.encode(plain), event, error),
        "reliable identity frame accepted");
  CHECK(event.kind == SessionEventKind::reliable_command && event.epoch == 7 &&
            event.sequence == 3 && event.command_id == 91,
        "reliable identity ids");
  CHECK(event.command.known && event.command.id == 91 && event.command.text == "abc",
        "identity text parsed");
  CHECK(session.server_epoch() == 7 && session.epoch_known(), "epoch tracked");

  // notice command 78: command varuint + cstring text + rgb.
  payload = {78, 'h', 'i', 0, 1, 2, 3};
  plain = {5};
  write_varuint(plain, 7);
  body = build_reliable(4, 78, payload);
  transform_reliable_body(body);
  plain.insert(plain.end(), body.begin(), body.end());
  CHECK(session.receive_outer(server.encode(plain), event, error),
        "reliable notice frame accepted");
  CHECK(event.command.known && event.command.text == "hi" &&
            event.command.red == 1 && event.command.green == 2 &&
            event.command.blue == 3,
        "notice parsed");

  // Unknown command 200: command varuint + opaque tail kept.
  payload = {0xc8, 0x01, 9, 9};
  plain = {5};
  write_varuint(plain, 7);
  body = build_reliable(5, 200, payload);
  transform_reliable_body(body);
  plain.insert(plain.end(), body.begin(), body.end());
  CHECK(session.receive_outer(server.encode(plain), event, error),
        "unknown command frame accepted");
  CHECK(!event.command.known && event.command.id == 200 &&
            event.command.tail.size() == 2 && event.command.tail[0] == 9,
        "unknown command tail kept");

  // Missing epoch.
  plain = {5};
  const std::vector<std::uint8_t> x_payload = {'x', 0};
  body = build_reliable(1, 91, x_payload);
  transform_reliable_body(body);
  plain.insert(plain.end(), body.begin(), body.end());
  CHECK(!session.receive_outer(server.encode(plain), event, error),
        "reliable frame without epoch rejected");
}

void test_v1_world_frames() {
  WorldSession session;
  ServerEncoder server;
  SessionEvent event;
  std::string error;

  const auto empty = make_v1_frame(3, 9, 0, empty_v1_block());
  CHECK(session.receive_outer(server.encode(empty), event, error),
        "v1 empty frame accepted");
  CHECK(event.kind == SessionEventKind::world_v1 && event.epoch == 3 &&
            event.tick == 9 && event.input_ack == 0,
        "v1 empty frame fields");
  CHECK(session.entities().size() == 0 && session.last_tick() == 9,
        "v1 empty frame state");

  const auto sparse = make_v1_frame(3, 10, 0, sparse_v1_block());
  CHECK(session.receive_outer(server.encode(sparse), event, error),
        "v1 sparse frame accepted");
  const EntityState* entity = session.entities().find(5);
  CHECK(entity != nullptr, "v1 sparse entity present");
  if (entity != nullptr) {
    CHECK(entity->health.health == 200 && entity->radius.radius == 3.5f,
          "v1 sparse fields applied");
  }

  const auto truncated = make_v1_frame(3, 11, 0, {0, 0, 0, 0});
  CHECK(!session.receive_outer(server.encode(truncated), event, error),
        "v1 truncated block rejected");
}

void test_v2_world_frames() {
  WorldSession session;
  ServerEncoder server;
  SessionEvent event;
  std::string error;

  CHECK(session.receive_outer(server.encode({6, 2}), event, error),
        "v2 ack accepted");

  V2EncoderState encoder;
  std::vector<std::uint8_t> frame;

  V2EncodeView view1;
  view1.present = true;
  view1.camera_absolute = true;
  view1.has_camera_x = view1.has_camera_y = true;
  view1.camera_x_q4 = 0;
  view1.camera_y_q4 = 0;
  view1.has_zoom = true;
  view1.zoom_q12 = 4096;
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
  e1.qx = 24;
  e1.qy = -32;
  e1.angle = 0x4000;
  e1.parent = 0;
  e1.fields = {{1, u8_payload(100)}, {7, u8_payload(3)}};

  CHECK(encode_world_snapshot_v2(encoder, 7, 0, 0, true, {}, view1, {e1}, {}, frame, error),
        "v2 baseline encodes");
  CHECK(session.receive_outer(server.encode(frame), event, error),
        "v2 baseline accepted");
  CHECK(event.kind == SessionEventKind::world_v2 && event.epoch == 7 &&
            event.tick == 0 && session.v2_active(),
        "v2 baseline event");
  CHECK(session.entities().size() == 2, "v2 baseline store: view + entity");
  const EntityState* entity = session.entities().find(1);
  CHECK(entity != nullptr, "v2 entity 1 present");
  if (entity != nullptr) {
    CHECK(entity->radius.radius == 25.0f && entity->transform.qx == 24 &&
              entity->transform.qy == -32 && entity->transform.angle == 0x4000,
          "v2 entity geometry");
    CHECK(entity->health.health == 100 && entity->player.flower_skin == 3,
          "v2 entity fields");
  }
  const EntityState* view = session.entities().find(v2_view_handle);
  CHECK(view != nullptr && view->view.camera_initialized &&
            view->view.zoom == 1.0f && view->view.follow == 1,
        "v2 view state");

  // Delta frame: camera delta, zoom, split, entity move + new arriving entity.
  V2EncodeView view2;
  view2.present = true;
  view2.has_camera_x = view2.has_camera_y = true;
  view2.camera_x_q4 = 16;
  view2.camera_y_q4 = -8;
  view2.has_zoom = true;
  view2.zoom_q12 = 8192;
  view2.has_split = true;
  view2.split_handles = {100};

  V2EncodeEntity m1;
  m1.handle = 1;
  m1.qx = 32;
  m1.qy = -32;
  m1.angle = 0;
  m1.parent = 0;
  m1.fields = {{1, u8_payload(90)}};
  V2EncodeEntity e2;
  e2.handle = 100;
  e2.is_new = true;
  e2.radius = 5.0f;
  e2.qx = 8;
  e2.qy = 4;
  e2.angle = 0;
  e2.parent = 0;

  CHECK(encode_world_snapshot_v2(encoder, 7, 1, 0, false, {}, view2, {m1, e2}, {}, frame,
                                 error),
        "v2 delta encodes");
  CHECK(session.receive_outer(server.encode(frame), event, error),
        "v2 delta accepted");
  CHECK(event.kind == SessionEventKind::world_v2 && event.tick == 1 &&
            session.entities().size() == 3,
        "v2 delta store size");
  entity = session.entities().find(1);
  CHECK(entity != nullptr && entity->transform.qx == 32 && entity->transform.qy == -32 &&
            entity->health.health == 90,
        "v2 delta move applied");
  CHECK(session.entities().find(100) != nullptr, "v2 new entity applied");
  view = session.entities().find(v2_view_handle);
  CHECK(view != nullptr && view->view.camera_qx == 16 && view->view.camera_qy == -8 &&
            view->view.zoom == 2.0f && view->view.split_handles.size() == 1 &&
            view->view.split_handles[0] == 100,
        "v2 view delta applied");

  // Truncated v2 frame is rejected without touching the store.
  std::vector<std::uint8_t> truncated = frame;
  truncated.pop_back();
  CHECK(!session.receive_outer(server.encode(truncated), event, error),
        "truncated v2 frame rejected");
  CHECK(!error.empty(), "v2 error message set");
}

void test_request_builders() {
  WorldSession session;
  ClientTxDecoder client_decoder;

  auto decode_request = [&](const std::vector<std::uint8_t>& frame, std::uint32_t& epoch,
                            ReliableFrame& reliable,
                            std::vector<std::uint8_t>& payload_copy) -> bool {
    auto plain = client_decoder.decode(frame);
    if (plain.size() < 2 || plain[0] != 1) return false;
    std::span<const std::uint8_t> rest(plain.data() + 1, plain.size() - 1);
    if (!read_varuint(rest, epoch)) return false;
    std::vector<std::uint8_t> body(rest.begin(), rest.end());
    transform_reliable_body(body);
    if (!parse_reliable(body, reliable)) return false;
    payload_copy.assign(reliable.payload.begin(), reliable.payload.end());
    return true;
  };

  std::uint32_t epoch = 0;
  ReliableFrame reliable;
  std::vector<std::uint8_t> payload_copy;
  const auto input = session.build_input_request(7, 11, 5, 1.5f, 300.0f, 2, 1.25f);
  CHECK(decode_request(input, epoch, reliable, payload_copy) && epoch == 7 &&
            reliable.sequence == 11 && reliable.command == 73 && payload_copy.size() == 14,
        "input request envelope");
  if (payload_copy.size() == 14) {
    std::span<const std::uint8_t> payload(payload_copy);
    std::uint32_t button = 0;
    CHECK(read_varuint(payload, button) && button == 5 && payload.size() == 13,
          "input button");
    auto read_f32 = [](std::span<const std::uint8_t> bytes) {
      std::uint32_t bits = 0;
      std::memcpy(&bits, bytes.data(), 4);
      float value = 0;
      std::memcpy(&value, &bits, 4);
      return value;
    };
    const float direction = read_f32(payload.subspan(0, 4));
    const float distance = read_f32(payload.subspan(4, 4));
    const std::uint8_t control = payload[8];
    const float zoom = read_f32(payload.subspan(9, 4));
    CHECK(direction == 1.5f && distance == 300.0f && control == 2 && zoom == 1.25f,
          "input payload values");
  }

  const auto ready = session.build_ready_request(7, 12, 1);
  CHECK(decode_request(ready, epoch, reliable, payload_copy) && epoch == 7 &&
            reliable.sequence == 12 && reliable.command == 93 &&
            payload_copy == std::vector<std::uint8_t>({1}),
        "ready request");

  const auto loaded = session.build_world_loaded_request(7, 13, "Garden");
  CHECK(decode_request(loaded, epoch, reliable, payload_copy) && epoch == 7 &&
            reliable.sequence == 13 && reliable.command == 53 &&
            payload_copy == std::vector<std::uint8_t>({'G', 'a', 'r', 'd', 'e', 'n', 0}),
        "world loaded request");
}

}  // namespace

int main() {
  test_token_disconnect_unknown();
  test_protocol_negotiation_and_builders();
  test_reliable_commands();
  test_request_builders();
  test_v1_world_frames();
  test_v2_world_frames();
  std::printf("world session test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
