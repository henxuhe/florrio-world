#include "content_api.h"

#include "../content/petal_catalog.hpp"
#include "../content/rarity_table.hpp"

namespace {

using namespace florr::client::content;

// One process-wide registry per table; the rebuilt client is a single wasm
// instance, so function-local statics are the natural owner.
RarityRegistry& rarity_registry() {
  static RarityRegistry registry;
  return registry;
}

PetalRegistry& petal_registry() {
  static PetalRegistry registry;
  return registry;
}

}  // namespace

extern "C" {

int florr_content_add_rarity(std::uint8_t id, const char* key, const char* name,
                             std::uint32_t color) {
  if (key == nullptr || name == nullptr) return 0;
  return rarity_registry().add(id, key, name, color) ? 1 : 0;
}

int florr_content_add_petal(std::uint16_t id, const char* sid, const char* name,
                            float health, float damage, std::uint32_t reload_ms,
                            float radius) {
  if (sid == nullptr || name == nullptr) return 0;
  return petal_registry().add(id, sid, name, health, damage, reload_ms, radius) ? 1 : 0;
}

std::uint32_t florr_content_rarity_color(std::uint8_t id) {
  RarityInfo info{};
  if (!rarity_registry().find(id, info)) return 0xFFFFFFFFu;
  return info.color;
}

int florr_content_rarity_info(std::uint8_t id, std::uint32_t* out_color,
                              const char** out_key, const char** out_name) {
  RarityInfo info{};
  if (!rarity_registry().find(id, info)) return 0;
  if (out_color != nullptr) *out_color = info.color;
  // Generated table rows come from string literals (NUL-terminated), and
  // custom rows store their text in NUL-terminated fixed buffers.
  if (out_key != nullptr) *out_key = info.key.data();
  if (out_name != nullptr) *out_name = info.name.data();
  return 1;
}

int florr_content_petal_info(std::uint16_t id, const char** out_sid,
                             const char** out_name, float* out_health,
                             float* out_damage, std::uint32_t* out_reload_ms,
                             float* out_radius) {
  PetalInfo info{};
  if (!petal_registry().find(id, info)) return 0;
  if (out_sid != nullptr) *out_sid = info.sid.data();
  if (out_name != nullptr) *out_name = info.name.data();
  if (out_health != nullptr) *out_health = info.health;
  if (out_damage != nullptr) *out_damage = info.damage;
  if (out_reload_ms != nullptr) *out_reload_ms = info.reload_ms;
  if (out_radius != nullptr) *out_radius = info.radius;
  return 1;
}

std::uint32_t florr_content_custom_rarity_count(void) {
  return static_cast<std::uint32_t>(rarity_registry().custom_count());
}

std::uint32_t florr_content_custom_petal_count(void) {
  return static_cast<std::uint32_t>(petal_registry().custom_count());
}

}  // extern "C"
