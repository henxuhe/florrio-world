#pragma once

// Render-facing projection of the entity store: a flat, deterministic copy of
// the fields a future renderer / UI layer needs. No pointers into the store.

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "components.hpp"

namespace florr::client::world {

struct ViewEntity {
  std::uint32_t handle = 0;
  std::uint32_t component_mask = 0;
  bool arriving = false;

  bool has_transform = false;
  float x = 0.0f;
  float y = 0.0f;
  std::uint16_t angle = 0;
  std::uint32_t parent = 0;

  bool has_radius = false;
  std::uint8_t radius_flags = 0;
  float radius = 0.0f;

  std::uint8_t render_layer = 0;
  std::uint8_t render_flags = 0;
  std::uint8_t flower_flags = 0;
  std::uint8_t flower_skin = 0;
  std::uint8_t gaze = 0;
  std::uint8_t health = 0;
  std::uint8_t shield = 0;
  std::uint8_t health_flags = 0;

  bool has_petal = false;
  Descriptor petal{};
  bool has_mob = false;
  Descriptor mob{};
  bool has_loot = false;
  std::uint8_t loot_flags = 0;
  std::uint32_t loot_type = 0;
  std::uint8_t loot_rarity = 0;
  std::uint32_t loot_count = 0;

  bool has_name = false;
  std::string name;
  std::uint16_t effect_flags = 0;

  bool is_view = false;
  float camera_x = 0.0f;
  float camera_y = 0.0f;
  float zoom = 0.0f;
  std::uint32_t follow = 0;
  std::uint8_t view_flags = 0;
  bool camera_initialized = false;
  std::vector<std::uint32_t> split_handles;
};

inline ViewEntity view_from_state(const EntityState& state) {
  ViewEntity view;
  view.handle = state.handle;
  view.component_mask = state.component_mask;
  view.arriving = state.arriving;

  if (state.has_component(7)) {
    view.has_transform = true;
    view.x = state.transform.x;
    view.y = state.transform.y;
    view.angle = state.transform.angle;
    view.parent = state.transform.parent;
  }
  if (state.has_component(4)) {
    view.has_radius = true;
    view.radius_flags = state.radius.flags;
    view.radius = state.radius.radius;
  }
  if (state.has_component(6)) {
    view.render_layer = state.style.render_layer;
    view.render_flags = state.style.render_flags;
  }
  if (state.has_component(2)) {
    view.flower_flags = state.player.flower_flags;
    view.flower_skin = state.player.flower_skin;
    view.gaze = state.player.gaze;
  }
  if (state.has_component(1)) {
    view.health = state.health.health;
    view.shield = state.health.shield;
    view.health_flags = state.health.flags;
  }
  if (state.has_component(3)) {
    view.has_petal = true;
    view.petal = state.petal.descriptor;
  }
  if (state.has_component(17)) {
    view.has_mob = true;
    view.mob = state.mob.descriptor;
  }
  if (state.has_component(8)) {
    view.has_loot = true;
    view.loot_flags = state.loot.flags;
    view.loot_type = state.loot.descriptor_type;
    view.loot_rarity = state.loot.descriptor_rarity;
    view.loot_count = state.loot.count;
  }
  if (state.has_component(15)) {
    view.has_name = !state.name.name.empty();
    view.name = state.name.name;
  }
  if (state.has_component(14)) {
    view.effect_flags = state.effects.effect_flags;
  }
  if (state.has_component(13)) {
    view.is_view = true;
    view.camera_x = state.view.camera_x;
    view.camera_y = state.view.camera_y;
    view.zoom = state.view.zoom;
    view.follow = state.view.follow;
    view.view_flags = state.view.flags;
    view.camera_initialized = state.view.camera_initialized;
    view.split_handles = state.view.split_handles;
  }
  return view;
}

// Deterministic render order: render_layer ascending, then handle ascending.
inline std::vector<ViewEntity> collect_view(const EntityStore& store) {
  std::vector<ViewEntity> out;
  out.reserve(store.size());
  for (const auto& entry : store.entities()) {
    out.push_back(view_from_state(entry.second));
  }
  std::sort(out.begin(), out.end(), [](const ViewEntity& a, const ViewEntity& b) {
    if (a.render_layer != b.render_layer) return a.render_layer < b.render_layer;
    return a.handle < b.handle;
  });
  return out;
}

}  // namespace florr::client::world
