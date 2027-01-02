// C ABI wrapper around the rebuilt client's WorldSession.
//
// The host (original client.js or a future shim) can drive the session through
// these functions: feed raw server frames, build C->S frames, and read the
// resulting state. No exceptions, no RTTI (client wasm flags).

#include "session_api.h"

#include <cstring>
#include <new>
#include <span>
#include <string>
#include <vector>

#include "../net/world_session.hpp"

struct florr_session {
  florr::client::net::WorldSession session;
  std::vector<std::uint8_t> last_frame;
  std::string last_error;
};

namespace {

using florr::client::net::SessionEvent;
using florr::client::net::SessionEventKind;
using florr::client::net::WorldSession;

std::size_t store_frame(florr_session* session, std::vector<std::uint8_t>&& frame) {
  if (frame.empty()) {
    session->last_frame.clear();
    return 0;
  }
  session->last_frame = std::move(frame);
  return session->last_frame.size();
}

const char* text_or_empty(const char* text) { return text == nullptr ? "" : text; }

}  // namespace

extern "C" {

florr_session* florr_session_create(void) { return new (std::nothrow) florr_session(); }

void florr_session_destroy(florr_session* session) { delete session; }

int florr_session_receive(florr_session* session, const std::uint8_t* data,
                          std::size_t size, std::uint8_t* out_event_kind,
                          std::uint8_t* out_opcode, std::uint32_t* out_epoch,
                          std::uint32_t* out_tick) {
  if (session == nullptr || (data == nullptr && size != 0)) return 0;
  SessionEvent event;
  std::string error;
  const bool ok = session->session.receive_outer(
      std::span<const std::uint8_t>(data, size), event, error);
  session->last_error = ok ? std::string() : error;
  if (out_event_kind != nullptr) {
    *out_event_kind = static_cast<std::uint8_t>(event.kind);
  }
  if (out_opcode != nullptr) *out_opcode = event.opcode;
  if (out_epoch != nullptr) *out_epoch = event.epoch;
  if (out_tick != nullptr) *out_tick = event.tick;
  return ok ? 1 : 0;
}

std::size_t florr_session_build_hello(florr_session* session, const char* build,
                                      const char* account_token) {
  if (session == nullptr) return 0;
  return store_frame(session, session->session.build_hello(
                                  text_or_empty(build), text_or_empty(account_token)));
}

std::size_t florr_session_build_resume(florr_session* session, const char* token) {
  if (session == nullptr) return 0;
  return store_frame(session, session->session.build_resume(text_or_empty(token)));
}

std::size_t florr_session_build_protocol_request(florr_session* session) {
  if (session == nullptr) return 0;
  return store_frame(session, session->session.build_protocol_request());
}

std::size_t florr_session_build_world_receipt(florr_session* session,
                                              std::uint32_t epoch,
                                              std::uint32_t tick) {
  if (session == nullptr) return 0;
  return store_frame(session, session->session.build_world_receipt(epoch, tick));
}

std::size_t florr_session_build_input(florr_session* session, std::uint32_t epoch,
                                      std::uint32_t sequence, std::uint32_t button,
                                      float direction, float distance,
                                      std::uint8_t control, float zoom) {
  if (session == nullptr) return 0;
  return store_frame(session, session->session.build_input_request(
                                  epoch, sequence, button, direction, distance,
                                  control, zoom));
}

std::size_t florr_session_build_ready(florr_session* session, std::uint32_t epoch,
                                      std::uint32_t sequence, std::uint8_t flag) {
  if (session == nullptr) return 0;
  return store_frame(session,
                     session->session.build_ready_request(epoch, sequence, flag));
}

std::size_t florr_session_build_world_loaded(florr_session* session,
                                             std::uint32_t epoch,
                                             std::uint32_t sequence,
                                             const char* map_name) {
  if (session == nullptr) return 0;
  return store_frame(session, session->session.build_world_loaded_request(
                                  epoch, sequence, text_or_empty(map_name)));
}

std::size_t florr_session_build_request(florr_session* session,
                                        std::uint32_t epoch,
                                        std::uint32_t sequence,
                                        std::uint32_t command,
                                        const std::uint8_t* payload,
                                        std::size_t payload_size) {
  if (session == nullptr || (payload == nullptr && payload_size != 0)) return 0;
  return store_frame(session, session->session.build_reliable_request(
                                  epoch, sequence, command,
                                  std::span<const std::uint8_t>(payload, payload_size)));
}

const std::uint8_t* florr_session_last_frame(const florr_session* session,
                                             std::size_t* out_size) {
  if (out_size != nullptr) *out_size = 0;
  if (session == nullptr || session->last_frame.empty()) return nullptr;
  if (out_size != nullptr) *out_size = session->last_frame.size();
  return session->last_frame.data();
}

std::uint32_t florr_session_protocol_version(const florr_session* session) {
  return session == nullptr ? 1u : session->session.protocol_version();
}

int florr_session_v2_active(const florr_session* session) {
  return session != nullptr && session->session.v2_active() ? 1 : 0;
}

int florr_session_connected(const florr_session* session) {
  return session != nullptr && session->session.connected() ? 1 : 0;
}

std::uint32_t florr_session_entity_count(const florr_session* session) {
  return session == nullptr
             ? 0u
             : static_cast<std::uint32_t>(session->session.entities().size());
}

const char* florr_session_last_error(const florr_session* session) {
  if (session == nullptr || session->last_error.empty()) return "";
  return session->last_error.c_str();
}

}  // extern "C"
