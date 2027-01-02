#pragma once

// Content extension ABI for the rebuilt client. The original client.js host can
// register new petals (ids > 118) and new rarities (ids > 9) into the client
// data layer without touching the wire format: petal descriptors already carry
// the petal type as a varuint and the rarity as a u8. All functions are
// exception-free and never throw.

#include <cstdint>

#ifdef __cplusplus
extern "C" {
#endif

// Registers a new rarity id (10..255). Returns 1 on success, 0 when the id is
// a built-in, duplicate, or the key/name is empty or too long.
int florr_content_add_rarity(std::uint8_t id, const char* key, const char* name,
                             std::uint32_t color);

// Registers a new petal id (> 118). Returns 1 on success, 0 when the id is a
// built-in, duplicate, the sid/name is empty or too long, or a stat is
// negative/non-finite.
int florr_content_add_petal(std::uint16_t id, const char* sid, const char* name,
                            float health, float damage, std::uint32_t reload_ms,
                            float radius);

// 0xRRGGBB for a built-in or registered rarity; 0xFFFFFFFF when unknown.
std::uint32_t florr_content_rarity_color(std::uint8_t id);

// Looks up a built-in or registered rarity. Returns 1 when found and fills the
// out parameters (any may be null); *out_key/*out_name point at stable
// NUL-terminated strings owned by the registry. Returns 0 when unknown.
int florr_content_rarity_info(std::uint8_t id, std::uint32_t* out_color,
                              const char** out_key, const char** out_name);

// Looks up a built-in or registered petal. Returns 1 when found and fills the
// out parameters (any may be null). Returns 0 when unknown.
int florr_content_petal_info(std::uint16_t id, const char** out_sid,
                             const char** out_name, float* out_health,
                             float* out_damage, std::uint32_t* out_reload_ms,
                             float* out_radius);

// Number of custom (host-registered) entries currently in the tables.
std::uint32_t florr_content_custom_rarity_count(void);
std::uint32_t florr_content_custom_petal_count(void);

#ifdef __cplusplus
}  // extern "C"
#endif
