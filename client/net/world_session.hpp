#pragma once

// Session frame router for the rebuilt client: one physical WebSocket message
// goes through the outer codec, then the server opcode is dispatched to the
// token / reliable command / v1 world / v2 world / disconnect / protocol ack
// handlers, and world snapshots are applied to an EntityStore.
//
// Wire facts: docs/protocol/transport.md, docs/protocol/codec.md,
// docs/client/protocol-v2-bandwidth.md. Exception-free (client wasm flags).

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "../wire/codec.hpp"
#include "../wire/protocol_v2.hpp"
#include "../wire/reliable.hpp"
#include "../world/components.hpp"
#include "../world/snapshot_decoder.hpp"
#include "../world/snapshot_v2.hpp"
#include "server_commands.hpp"

namespace florr::client::net {

enum class SessionEventKind {
  none,
  token,
  protocol_ack,
  reliable_command,
  world_v1,
  world_v2,
  disconnect,
  unknown,
};

struct SessionEvent {
  SessionEventKind kind = SessionEventKind::none;
  std::uint8_t opcode = 0;
  std::uint32_t epoch = 0;
  std::uint32_t sequence = 0;
  std::uint32_t command_id = 0;
  std::uint32_t reason = 0;
  std::uint32_t tick = 0;
  std::uint32_t input_ack = 0;
  bool accepted = false;
  std::string token;
  ServerCommand command;
};

namespace detail {

inline bool read_cstring(std::span<const std::uint8_t>& bytes, std::string& out,
                         std::size_t limit = 4096) {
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

inline void append_cstring(std::vector<std::uint8_t>& out, const std::string& text) {
  out.insert(out.end(), text.begin(), text.end());
  out.push_back(0);
}

inline void append_f32(std::vector<std::uint8_t>& out, float value) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  for (int shift = 0; shift < 32; shift += 8) {
    out.push_back(static_cast<std::uint8_t>((bits >> shift) & 0xff));
  }
}

}  // namespace detail

class WorldSession {
 public:
  WorldSession() = default;

  void reset() {
    codec_.reset();
    store_.clear();
    command_payload_.clear();
    connection_token_.clear();
    connected_ = false;
    protocol_version_ = 1;
    v2_active_ = false;
    server_epoch_ = 0;
    epoch_known_ = false;
    last_tick_ = 0;
    tick_known_ = false;
  }

  // One physical WebSocket message from the server. Decodes the outer codec
  // and routes the frame; on failure event.kind is none and error explains.
  bool receive_outer(std::span<const std::uint8_t> raw_frame, SessionEvent& event,
                     std::string& error) {
    event = SessionEvent{};
    error.clear();
    wire::Codec::Result decoded = codec_.decode(raw_frame);
    if (!decoded.ok || decoded.bytes.empty()) {
      error = "outer frame rejected by codec";
      return false;
    }
    return handle_decoded(decoded.bytes, event, error);
  }

  // Routes one already codec-decoded outer frame (first byte is the opcode).
  bool handle_decoded(std::span<const std::uint8_t> frame, SessionEvent& event,
                      std::string& error) {
    event = SessionEvent{};
    error.clear();
    if (frame.empty()) {
      error = "empty outer frame";
      return false;
    }
    const std::uint8_t opcode = frame[0];
    const auto body = frame.subspan(1);
    event.opcode = opcode;
    switch (opcode) {
      case 0: {  // disconnect: reason varuint
        auto rest = body;
        std::uint32_t reason = 0;
        if (!wire::read_varuint(rest, reason) || !rest.empty()) {
          error = "disconnect: invalid reason";
          return false;
        }
        event.kind = SessionEventKind::disconnect;
        event.reason = reason;
        connected_ = false;
        return true;
      }
      case 3: {  // connection token cstring
        auto rest = body;
        std::string token;
        if (!detail::read_cstring(rest, token) || !rest.empty()) {
          error = "token: invalid payload";
          return false;
        }
        connection_token_ = token;
        connected_ = true;
        event.kind = SessionEventKind::token;
        event.token = std::move(token);
        return true;
      }
      case 5: {  // reliable command stream: epoch varuint + static-XOR body
        auto rest = body;
        std::uint32_t epoch = 0;
        if (!wire::read_varuint(rest, epoch)) {
          error = "reliable: missing epoch";
          return false;
        }
        std::vector<std::uint8_t> plain(rest.begin(), rest.end());
        wire::transform_reliable_body(plain);
        wire::ReliableFrame frame_body;
        if (!wire::parse_reliable(plain, frame_body)) {
          error = "reliable: invalid body";
          return false;
        }
        // Keep the decoded payload alive: ServerCommand::blob/tail are spans
        // into it and stay valid until the next frame is decoded.
        command_payload_.assign(frame_body.payload.begin(), frame_body.payload.end());
        ServerCommand command;
        if (!decode_server_command(command_payload_, command)) {
          error = "reliable: invalid command payload";
          return false;
        }
        server_epoch_ = epoch;
        epoch_known_ = true;
        event.kind = SessionEventKind::reliable_command;
        event.epoch = epoch;
        event.sequence = frame_body.sequence;
        event.command_id = frame_body.command;
        event.command = std::move(command);
        return true;
      }
      case 6: {  // protocol ack: [6, accepted_version]
        std::uint8_t accepted_version = 0;
        if (!wire::v2::parse_protocol_ack(frame, accepted_version)) {
          error = "protocol ack: invalid frame";
          return false;
        }
        protocol_version_ = accepted_version == wire::v2::protocol_version ? 2u : 1u;
        v2_active_ = protocol_version_ == 2u;
        event.kind = SessionEventKind::protocol_ack;
        event.accepted = v2_active_;
        return true;
      }
      case 7: {  // v2 world snapshot
        world::V2WorldFrame snapshot;
        if (!world::decode_world_snapshot_v2(frame, snapshot, error)) return false;
        if (!world::apply_world_snapshot_v2(snapshot, store_, error)) return false;
        v2_active_ = true;
        server_epoch_ = snapshot.epoch;
        epoch_known_ = true;
        last_tick_ = snapshot.tick;
        tick_known_ = true;
        event.kind = SessionEventKind::world_v2;
        event.epoch = snapshot.epoch;
        event.tick = snapshot.tick;
        event.input_ack = snapshot.input_ack;
        return true;
      }
      case 1: {  // v1 world snapshot
        world::WorldSnapshot snapshot;
        if (!world::decode_world_snapshot(frame, snapshot)) {
          error = "v1 world snapshot: decode failed";
          return false;
        }
        if (!world::apply_world_snapshot(snapshot, store_, error)) return false;
        server_epoch_ = snapshot.epoch;
        epoch_known_ = true;
        last_tick_ = snapshot.tick;
        tick_known_ = true;
        event.kind = SessionEventKind::world_v1;
        event.epoch = snapshot.epoch;
        event.tick = snapshot.tick;
        event.input_ack = snapshot.input_ack;
        return true;
      }
      default:
        event.kind = SessionEventKind::unknown;
        return true;
    }
  }

  // C -> S builders (outer codec applied, TX state advances).

  // Guest hello: [48, build cstring, account token cstring, build cstring].
  std::vector<std::uint8_t> build_hello(const std::string& build,
                                        const std::string& account_token) {
    std::vector<std::uint8_t> frame = {48};
    detail::append_cstring(frame, build);
    detail::append_cstring(frame, account_token);
    detail::append_cstring(frame, build);
    return encode_outer(frame);
  }

  // Resume hello: [49, connection token cstring].
  std::vector<std::uint8_t> build_resume(const std::string& token) {
    std::vector<std::uint8_t> frame = {49};
    detail::append_cstring(frame, token);
    return encode_outer(frame);
  }

  // Protocol v2 request: [50, 2].
  std::vector<std::uint8_t> build_protocol_request() {
    return encode_outer(wire::v2::build_client_protocol_request());
  }

  // World receipt: [2, epoch varuint, tick varuint].
  std::vector<std::uint8_t> build_world_receipt(std::uint32_t epoch, std::uint32_t tick) {
    std::vector<std::uint8_t> frame = {2};
    wire::write_varuint(frame, epoch);
    wire::write_varuint(frame, tick);
    return encode_outer(frame);
  }

  // Reliable request: [1, epoch varuint, XOR(sequence + command + payload)].
  std::vector<std::uint8_t> build_reliable_request(std::uint32_t epoch, std::uint32_t sequence,
                                                   std::uint32_t command,
                                                   std::span<const std::uint8_t> payload) {
    std::vector<std::uint8_t> frame = {1};
    wire::write_varuint(frame, epoch);
    auto body = wire::build_reliable(sequence, command, payload);
    wire::transform_reliable_body(body);
    frame.insert(frame.end(), body.begin(), body.end());
    return encode_outer(frame);
  }

  // Reliable receipt: [4, epoch varuint, opaque first varuint] (not XORed).
  std::vector<std::uint8_t> build_reliable_receipt(std::uint32_t epoch, std::uint32_t opaque) {
    std::vector<std::uint8_t> frame = {4};
    wire::write_varuint(frame, epoch);
    wire::write_varuint(frame, opaque);
    return encode_outer(frame);
  }

  // Input request (client command 73): button varuint, direction f32,
  // distance f32, control u8, zoom f32 (protocol/builds/52618cae.json
  // clientPayloads.input).
  std::vector<std::uint8_t> build_input_request(std::uint32_t epoch, std::uint32_t sequence,
                                                std::uint32_t button, float direction,
                                                float distance, std::uint8_t control,
                                                float zoom) {
    std::vector<std::uint8_t> payload;
    wire::write_varuint(payload, button);
    detail::append_f32(payload, direction);
    detail::append_f32(payload, distance);
    payload.push_back(control);
    detail::append_f32(payload, zoom);
    return build_reliable_request(epoch, sequence, 73, payload);
  }

  // Ready request (client command 93, payload u8).
  std::vector<std::uint8_t> build_ready_request(std::uint32_t epoch, std::uint32_t sequence,
                                                std::uint8_t flag) {
    std::vector<std::uint8_t> payload = {flag};
    return build_reliable_request(epoch, sequence, 93, payload);
  }

  // World loaded request (client command 53, payload cstring map name).
  std::vector<std::uint8_t> build_world_loaded_request(std::uint32_t epoch,
                                                       std::uint32_t sequence,
                                                       const std::string& map_name) {
    std::vector<std::uint8_t> payload;
    detail::append_cstring(payload, map_name);
    return build_reliable_request(epoch, sequence, 53, payload);
  }

  std::uint32_t protocol_version() const { return protocol_version_; }
  bool v2_active() const { return v2_active_; }
  std::uint32_t server_epoch() const { return server_epoch_; }
  bool epoch_known() const { return epoch_known_; }
  std::uint32_t last_tick() const { return last_tick_; }
  bool tick_known() const { return tick_known_; }
  const std::string& connection_token() const { return connection_token_; }
  bool connected() const { return connected_; }
  wire::Codec& codec() { return codec_; }
  world::EntityStore& entities() { return store_; }
  const world::EntityStore& entities() const { return store_; }

 private:
  std::vector<std::uint8_t> encode_outer(std::span<const std::uint8_t> plain) {
    wire::Codec::Result result = codec_.encode(plain);
    if (!result.ok) return {};
    return std::move(result.bytes);
  }

  wire::Codec codec_{};
  world::EntityStore store_{};
  std::vector<std::uint8_t> command_payload_;
  std::string connection_token_;
  bool connected_ = false;
  std::uint32_t protocol_version_ = 1;
  bool v2_active_ = false;
  std::uint32_t server_epoch_ = 0;
  bool epoch_known_ = false;
  std::uint32_t last_tick_ = 0;
  bool tick_known_ = false;
};

}  // namespace florr::client::net
