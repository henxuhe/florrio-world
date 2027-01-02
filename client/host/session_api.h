#pragma once

// C ABI for the rebuilt client's session layer. The original client.js host can
// call these exported functions (directly or through a small JS shim) without
// knowing the C++ types. All functions are exception-free and never throw.
//
// Frame building uses a session-owned buffer: one build call advances the TX
// codec state exactly once, then the host reads the bytes with
// florr_session_last_frame. This avoids "retry with a bigger buffer" state
// desynchronisation.

#include <cstddef>
#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct florr_session florr_session;

// Event kinds reported by florr_session_receive.
enum {
  FLORR_SESSION_EVENT_NONE = 0,
  FLORR_SESSION_EVENT_TOKEN = 1,
  FLORR_SESSION_EVENT_PROTOCOL_ACK = 2,
  FLORR_SESSION_EVENT_RELIABLE_COMMAND = 3,
  FLORR_SESSION_EVENT_WORLD_V1 = 4,
  FLORR_SESSION_EVENT_WORLD_V2 = 5,
  FLORR_SESSION_EVENT_DISCONNECT = 6,
  FLORR_SESSION_EVENT_UNKNOWN = 7,
};

florr_session* florr_session_create(void);
void florr_session_destroy(florr_session* session);

// Feeds one raw server outer frame (after WebSocket delivery, before/with
// codec). Returns 1 on success (the frame was decoded and routed), 0 on a
// protocol error. Output pointers may be null.
int florr_session_receive(florr_session* session, const std::uint8_t* data,
                          std::size_t size, std::uint8_t* out_event_kind,
                          std::uint8_t* out_opcode, std::uint32_t* out_epoch,
                          std::uint32_t* out_tick);

// Builders. Each returns the frame length (0 on error) and stores the frame in
// the session-owned buffer, read with florr_session_last_frame.
std::size_t florr_session_build_hello(florr_session* session, const char* build,
                                      const char* account_token);
std::size_t florr_session_build_resume(florr_session* session, const char* token);
std::size_t florr_session_build_protocol_request(florr_session* session);
std::size_t florr_session_build_world_receipt(florr_session* session,
                                              std::uint32_t epoch,
                                              std::uint32_t tick);
std::size_t florr_session_build_input(florr_session* session, std::uint32_t epoch,
                                      std::uint32_t sequence, std::uint32_t button,
                                      float direction, float distance,
                                      std::uint8_t control, float zoom);
std::size_t florr_session_build_ready(florr_session* session, std::uint32_t epoch,
                                      std::uint32_t sequence, std::uint8_t flag);
std::size_t florr_session_build_world_loaded(florr_session* session,
                                             std::uint32_t epoch,
                                             std::uint32_t sequence,
                                             const char* map_name);

// Generic reliable request builder: wraps an arbitrary command id + payload
// (use client/net/client_requests.hpp helpers for payload bytes).
std::size_t florr_session_build_request(florr_session* session,
                                        std::uint32_t epoch,
                                        std::uint32_t sequence,
                                        std::uint32_t command,
                                        const std::uint8_t* payload,
                                        std::size_t payload_size);

// Points at the most recently built frame; valid until the next build call or
// session destruction. Returns null and sets *out_size to 0 when empty.
const std::uint8_t* florr_session_last_frame(const florr_session* session,
                                             std::size_t* out_size);

// State getters.
std::uint32_t florr_session_protocol_version(const florr_session* session);
int florr_session_v2_active(const florr_session* session);
int florr_session_connected(const florr_session* session);
std::uint32_t florr_session_entity_count(const florr_session* session);
// Diagnostic text of the last failed receive; empty string when none. Pointer
// is valid until the next receive or session destruction.
const char* florr_session_last_error(const florr_session* session);

#ifdef __cplusplus
}  // extern "C"
#endif
