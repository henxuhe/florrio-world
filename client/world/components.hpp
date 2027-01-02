#pragma once

// Client entity component store and sparse/full entity installation.
//
// Mirrors the semantic destinations of the original world reader (f1568) and
// component installer (f2372) for build
// 52618caec8c835bda88ce34c17aa6214ef3f7f84. Field ids, payload shapes and
// component ids are taken from docs/protocol/projection.md,
// docs/protocol/projection-fields.json and
// docs/protocol/entity-components.json.
//
// The original writes into its own ECS memory layout; this store keeps the
// same named state in ordinary C++ structs so the rendering/content layers can
// consume it later. Fields with no entity destination here (social/scoreboard
// ids and any future field) are retained verbatim in `extra_fields` instead of
// being dropped.
//
// Exception-free: the client wasm build uses -fno-exceptions.

#include "snapshot_decoder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace florr::client::world {

inline constexpr std::uint32_t handle_slot_mask = 0x7fffu;
inline constexpr std::uint32_t handle_slot_bits = 15;

// Component id that a sparse field installs (0 = not an entity component).
constexpr std::uint32_t component_for_field(std::uint32_t id) {
  switch (id) {
    case 1: case 2: case 3:
      return 1;  // health
    case 6: case 7: case 8: case 11: case 12: case 13: case 14: case 15:
      return 2;  // player
    case 17: case 18:
      return 3;  // petal
    case 20:
      return 4;  // radius
    case 21: case 22: case 23: case 24: case 25: case 26:
      return 5;  // recharge
    case 27: case 28:
      return 6;  // style
    case 29: case 30: case 32:
      return 7;  // transform
    case 33: case 34: case 35:
      return 8;  // loot
    case 92: case 94:
      return 9;  // clock
    case 38:
      return 10;  // mob_state
    case 40:
      return 11;  // region
    case 44: case 45: case 47: case 48: case 50: case 51: case 52:
      return 13;  // view
    case 53: case 55: case 56:
      return 14;  // effects
    case 58: case 59:
      return 15;  // name
    case 60:
      return 16;  // web
    case 61: case 62:
      return 17;  // mob
    case 70:
      return 20;  // portal
    case 88: case 89:
      return 24;  // projectile
    case 100: case 101:
      return 27;  // attachment
    case 102:
      return 28;  // segment
    default:
      return 0;
  }
}

struct Descriptor {
  std::uint32_t type = 0;
  std::uint8_t rarity = 0;
};

struct HealthComponent {
  std::uint8_t health = 0;
  std::uint8_t shield = 0;
  std::uint8_t flags = 0;
};

struct PlayerComponent {
  std::uint8_t gaze = 0;
  std::uint32_t flower_flags = 0;
  std::uint8_t flower_skin = 0;
  std::uint8_t mana = 0;
  std::array<std::uint8_t, 14> talents{};
  float orbit_speed = 0.0f;
  std::array<Descriptor, max_equipment_slots> equipment{};
  std::uint8_t selected_loadout = 0;
};

struct PetalComponent {
  std::uint8_t flags = 0;
  Descriptor descriptor;
};

struct RadiusComponent {
  std::uint8_t flags = 0;
  float radius = 0.0f;
};

struct RechargeComponent {
  std::uint32_t slot_counter = 0;
  std::uint32_t slot_recharge = 0;
  std::uint8_t slot_health = 0;
  std::uint8_t slot_index = 0;
  std::uint8_t slot_flags = 0;
  std::array<std::uint32_t, max_slot_petals> slot_petals{};
};

struct StyleComponent {
  std::uint8_t render_layer = 0;
  std::uint8_t render_flags = 0;
};

struct TransformComponent {
  float x = 0.0f;
  float y = 0.0f;
  std::uint16_t angle = 0;
  std::uint32_t parent = 0;
  // Exact Q4 (1/16 unit) accumulator used by protocol v2 relative transforms.
  // v1 float fields refresh these whenever they arrive.
  std::int32_t qx = 0;
  std::int32_t qy = 0;
};

struct LootComponent {
  std::uint8_t flags = 0;
  std::uint8_t descriptor_variant = 0;
  std::uint32_t descriptor_type = 0;
  std::uint8_t descriptor_rarity = 0;
  std::uint32_t descriptor_value = 0;
  std::uint32_t count = 0;
};

struct ClockComponent {
  double unix_seconds = 0.0;
  double monotonic_milliseconds = 0.0;
};

struct MobStateComponent {
  std::uint8_t state = 0;
};

struct RegionComponent {
  std::uint32_t kind = 0;
  std::uint32_t seed = 0;
};

struct DeathSource {
  std::uint8_t variant = 0;
  std::uint32_t mob = 0;
  std::uint8_t rarity = 0;
  std::string text;
  std::uint32_t value = 0;
};

struct ViewComponent {
  std::uint32_t follow = 0;
  DeathSource death_source;
  float camera_x = 0.0f;
  float camera_y = 0.0f;
  float zoom = 0.0f;
  std::uint8_t flags = 0;
  // Protocol v2 camera accumulator (Q4) and split followers (field 48).
  std::int32_t camera_qx = 0;
  std::int32_t camera_qy = 0;
  bool camera_initialized = false;
  std::vector<std::uint32_t> split_handles;
};

struct StatusLabel {
  std::uint32_t slot = 0;  // 1-based indexed slot
  std::uint8_t variant = 0;
  std::uint32_t kind = 0;
  std::uint8_t extra1 = 0;
  std::uint8_t extra2 = 0;
  std::uint32_t number = 0;
};

struct EffectsComponent {
  std::uint16_t effect_flags = 0;
  float petal_reload_multiplier = 0.0f;
  std::vector<StatusLabel> status_labels;
};

struct NameComponent {
  std::string name;
  std::string metadata;
};

struct WebComponent {
  std::uint8_t flags = 0;
};

struct MobComponent {
  Descriptor descriptor;
  std::uint8_t flags = 0;
};

struct PortalComponent {
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
};

struct ProjectileComponent {
  std::uint32_t type = 0;
  std::uint8_t flags = 0;
};

struct AttachmentComponent {
  std::uint32_t attached_source = 0;
  std::uint32_t petal_owner = 0;
};

struct SegmentComponent {
  std::uint32_t segment_leader = 0;
};

struct AssemblerOffer {
  std::uint8_t present = 0;
  std::uint8_t recipe = 0;
  std::uint32_t rarity = 0;
};

struct UniqueCooldown {
  std::uint32_t index = 0;  // 1-based indexed slot
  std::uint64_t expires_at = 0;
};

struct ExtraField {
  std::uint32_t id = 0;
  std::vector<std::uint8_t> payload;
};

struct EntityState {
  std::uint32_t handle = 0;
  std::uint32_t component_mask = 0;
  bool arriving = false;

  HealthComponent health;
  PlayerComponent player;
  PetalComponent petal;
  RadiusComponent radius;
  RechargeComponent recharge;
  StyleComponent style;
  TransformComponent transform;
  LootComponent loot;
  ClockComponent clock;
  MobStateComponent mob_state;
  RegionComponent region;
  ViewComponent view;
  EffectsComponent effects;
  NameComponent name;
  WebComponent web;
  MobComponent mob;
  PortalComponent portal;
  ProjectileComponent projectile;
  AttachmentComponent attachment;
  SegmentComponent segment;

  AssemblerOffer assembler_offer;
  std::vector<UniqueCooldown> unique_cooldowns;
  std::vector<ExtraField> extra_fields;

  [[nodiscard]] bool has_component(std::uint32_t id) const {
    return id >= 1 && id <= 32 && (component_mask & (1u << (id - 1))) != 0;
  }
};

class EntityStore {
 public:
  EntityState* find(std::uint32_t handle) {
    const auto it = entities_.find(handle);
    return it == entities_.end() ? nullptr : &it->second;
  }

  const EntityState* find(std::uint32_t handle) const {
    const auto it = entities_.find(handle);
    return it == entities_.end() ? nullptr : &it->second;
  }

  // A handle is slot | (generation << 15). Installing a handle into a slot that
  // currently holds another generation replaces the old entity; sparse updates
  // keep the existing state.
  EntityState& upsert(std::uint32_t handle) {
    const std::uint32_t slot = handle & handle_slot_mask;
    const auto slot_it = slots_.find(slot);
    if (slot_it != slots_.end() && slot_it->second != handle) {
      entities_.erase(slot_it->second);
    }
    slots_[slot] = handle;
    auto [it, inserted] = entities_.try_emplace(handle);
    (void)inserted;
    it->second.handle = handle;
    return it->second;
  }

  // Deletion must match the full generation; a stale handle is ignored.
  bool remove(std::uint32_t handle) {
    const auto it = entities_.find(handle);
    if (it == entities_.end()) return false;
    entities_.erase(it);
    const auto slot_it = slots_.find(handle & handle_slot_mask);
    if (slot_it != slots_.end() && slot_it->second == handle) slots_.erase(slot_it);
    return true;
  }

  void clear() {
    entities_.clear();
    slots_.clear();
  }

  [[nodiscard]] std::size_t size() const { return entities_.size(); }
  [[nodiscard]] const std::unordered_map<std::uint32_t, EntityState>& entities() const {
    return entities_;
  }

 private:
  std::unordered_map<std::uint32_t, EntityState> entities_;
  std::unordered_map<std::uint32_t, std::uint32_t> slots_;
};

namespace detail {

inline void mark_component(EntityState& entity, std::uint32_t id) {
  if (id >= 1 && id <= 32) entity.component_mask |= (1u << (id - 1));
}

inline bool read_descriptor(SnapshotReader& reader, Descriptor& descriptor) {
  std::uint32_t type = 0;
  if (!reader.varuint(type)) return false;
  descriptor.type = type;
  descriptor.rarity = 0;
  if (type != 0 && !reader.u8(descriptor.rarity)) return false;
  return true;
}

inline bool read_cstring(SnapshotReader& reader, std::string& out, std::size_t limit) {
  std::span<const std::uint8_t> bytes;
  if (!reader.cstring(bytes, limit)) return false;
  out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
  return true;
}

}  // namespace detail

// Installs one decoded sparse field into `entity`. Returns false (with a
// diagnostic in `error`) for malformed payloads or trailing payload bytes.
inline bool install_field(EntityState& entity, const SnapshotField& field, std::string& error) {
  SnapshotReader reader(field.payload);
  auto bad = [&]() -> bool {
    error = "field " + std::to_string(field.id) + ": invalid payload";
    return false;
  };
  auto done = [&]() -> bool {
    if (reader.remaining() != 0) {
      error = "field " + std::to_string(field.id) + ": trailing payload bytes";
      return false;
    }
    return true;
  };

  const std::uint32_t component = component_for_field(field.id);
  switch (field.id) {
    case 1: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.health.health = value;
      break;
    }
    case 2: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.health.shield = value;
      break;
    }
    case 3: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.health.flags = value;
      break;
    }
    case 6: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.player.gaze = value;
      break;
    }
    case 7: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.player.flower_skin = value;
      break;
    }
    case 8: {
      std::uint32_t value = 0;
      if (!reader.varuint(value)) return bad();
      entity.player.flower_flags = value;
      break;
    }
    case 11: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.player.mana = value;
      break;
    }
    case 12: {
      std::span<const std::uint8_t> bytes;
      if (!reader.take(entity.player.talents.size(), bytes)) return bad();
      std::copy(bytes.begin(), bytes.end(), entity.player.talents.begin());
      break;
    }
    case 13: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.player.orbit_speed = value;
      break;
    }
    case 14: {
      std::uint32_t previous = 0;
      for (;;) {
        bool finished = false;
        if (!detail::indexed_tag(reader, previous, max_equipment_slots, finished)) return bad();
        if (finished) break;
        Descriptor descriptor;
        if (!detail::read_descriptor(reader, descriptor)) return bad();
        entity.player.equipment[previous - 1] = descriptor;
      }
      break;
    }
    case 15: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.player.selected_loadout = value;
      break;
    }
    case 17: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.petal.flags = value;
      break;
    }
    case 18: {
      if (!detail::read_descriptor(reader, entity.petal.descriptor)) return bad();
      break;
    }
    case 20: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.radius.radius = value;
      break;
    }
    case 21: {
      std::uint32_t value = 0;
      if (!reader.varuint(value)) return bad();
      entity.recharge.slot_counter = value;
      break;
    }
    case 22: {
      std::uint32_t value = 0;
      if (!reader.varuint(value)) return bad();
      entity.recharge.slot_recharge = value;
      break;
    }
    case 23: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.recharge.slot_health = value;
      break;
    }
    case 24: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.recharge.slot_index = value;
      break;
    }
    case 25: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.recharge.slot_flags = value;
      break;
    }
    case 26: {
      std::uint32_t previous = 0;
      for (;;) {
        bool finished = false;
        if (!detail::indexed_tag(reader, previous, max_slot_petals, finished)) return bad();
        if (finished) break;
        std::uint32_t handle = 0;
        if (!reader.typed_u32(handle)) return bad();
        entity.recharge.slot_petals[previous - 1] = handle;
      }
      break;
    }
    case 27: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.style.render_layer = value;
      break;
    }
    case 28: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.style.render_flags = value;
      break;
    }
    case 29: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.transform.x = value;
      entity.transform.qx = static_cast<std::int32_t>(std::llround(static_cast<double>(value) * 16.0));
      break;
    }
    case 30: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.transform.y = value;
      entity.transform.qy = static_cast<std::int32_t>(std::llround(static_cast<double>(value) * 16.0));
      break;
    }
    case 32: {
      std::uint16_t value = 0;
      if (!reader.u16le(value)) return bad();
      entity.transform.angle = value;
      break;
    }
    case 33: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.loot.flags = value;
      break;
    }
    case 34: {
      std::uint32_t variant = 0;
      if (!reader.varuint(variant) || variant > 1) return bad();
      entity.loot.descriptor_variant = static_cast<std::uint8_t>(variant);
      if (variant == 0) {
        std::uint32_t type = 0;
        if (!reader.varuint(type) || !reader.u8(entity.loot.descriptor_rarity)) return bad();
        entity.loot.descriptor_type = type;
      } else {
        std::uint32_t value = 0;
        if (!reader.varuint(value)) return bad();
        entity.loot.descriptor_value = value;
      }
      break;
    }
    case 35: {
      std::uint32_t value = 0;
      if (!reader.varuint(value)) return bad();
      entity.loot.count = value;
      break;
    }
    case 38: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.mob_state.state = value;
      break;
    }
    case 40: {
      std::uint32_t kind = 0;
      std::uint32_t seed = 0;
      if (!reader.varuint(kind) || !reader.varuint(seed)) return bad();
      entity.region.kind = kind;
      entity.region.seed = seed;
      break;
    }
    case 44: {
      std::uint32_t value = 0;
      if (!reader.typed_u32(value)) return bad();
      entity.view.follow = value;
      break;
    }
    case 45: {
      std::uint32_t variant = 0;
      if (!reader.varuint(variant) || variant > 2) return bad();
      entity.view.death_source.variant = static_cast<std::uint8_t>(variant);
      if (variant == 0) {
        if (!detail::read_cstring(reader, entity.view.death_source.text, max_string_bytes)) {
          return bad();
        }
      } else if (variant == 1) {
        if (!reader.varuint(entity.view.death_source.mob) ||
            !reader.u8(entity.view.death_source.rarity)) {
          return bad();
        }
      } else {
        if (!reader.varuint(entity.view.death_source.value)) return bad();
      }
      break;
    }
    case 47: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.view.camera_x = value;
      entity.view.camera_qx = static_cast<std::int32_t>(std::llround(static_cast<double>(value) * 16.0));
      break;
    }
    case 48: {
      // Field 48: view split follower list (server view_split_entities_delta).
      std::uint32_t count = 0;
      if (!reader.varuint(count) || count > max_view_split) return bad();
      entity.view.split_handles.clear();
      entity.view.split_handles.reserve(count);
      std::uint32_t previous = 0;
      for (std::uint32_t i = 0; i < count; ++i) {
        bool finished = false;
        if (!detail::indexed_tag(reader, previous, static_cast<std::uint32_t>(max_view_split),
                                 finished) ||
            finished) {
          return bad();
        }
        std::uint32_t handle = 0;
        if (!reader.typed_u32(handle)) return bad();
        entity.view.split_handles.push_back(handle);
      }
      if (count != 0) {
        std::uint32_t terminator = 0;
        if (!reader.varuint(terminator) || terminator != tag_end) return bad();
      }
      break;
    }
    case 50: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.view.camera_y = value;
      entity.view.camera_qy = static_cast<std::int32_t>(std::llround(static_cast<double>(value) * 16.0));
      break;
    }
    case 51: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.view.zoom = value;
      break;
    }
    case 52: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.view.flags = value;
      break;
    }
    case 53: {
      std::uint16_t value = 0;
      if (!reader.u16le(value)) return bad();
      entity.effects.effect_flags = value;
      break;
    }
    case 55: {
      float value = 0.0f;
      if (!reader.f32(value)) return bad();
      entity.effects.petal_reload_multiplier = value;
      break;
    }
    case 56: {
      entity.effects.status_labels.clear();
      std::uint32_t previous = 0;
      for (;;) {
        bool finished = false;
        if (!detail::indexed_tag(reader, previous, max_status_labels, finished)) return bad();
        if (finished) break;
        std::uint8_t present = 0;
        if (!reader.u8(present)) return bad();
        if (present == 0) continue;
        StatusLabel label;
        label.slot = previous;
        std::uint32_t variant = 0;
        if (!reader.varuint(variant)) return bad();
        label.variant = static_cast<std::uint8_t>(variant);
        if (variant == 0) {
          if (!reader.varuint(label.kind) || !reader.u8(label.extra1) ||
              !reader.u8(label.extra2)) {
            return bad();
          }
        } else if (variant == 2) {
          if (!reader.varuint(label.kind) || !reader.u8(label.extra1)) return bad();
        } else if (variant == 3) {
          if (!reader.varuint(label.kind) || !reader.u8(label.extra1)) return bad();
        } else {
          return bad();
        }
        if (!reader.varuint(label.number)) return bad();
        entity.effects.status_labels.push_back(label);
      }
      break;
    }
    case 58: {
      if (!detail::read_cstring(reader, entity.name.name, 96)) return bad();
      break;
    }
    case 59: {
      if (!detail::read_cstring(reader, entity.name.metadata, 96)) return bad();
      break;
    }
    case 60: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.web.flags = value;
      break;
    }
    case 61: {
      if (!detail::read_descriptor(reader, entity.mob.descriptor)) return bad();
      break;
    }
    case 62: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.mob.flags = value;
      break;
    }
    case 70: {
      if (!reader.u8(entity.portal.r) || !reader.u8(entity.portal.g) ||
          !reader.u8(entity.portal.b)) {
        return bad();
      }
      break;
    }
    case 88: {
      std::uint32_t value = 0;
      if (!reader.varuint(value)) return bad();
      entity.projectile.type = value;
      break;
    }
    case 89: {
      std::uint8_t value = 0;
      if (!reader.u8(value)) return bad();
      entity.projectile.flags = value;
      break;
    }
    case 92: {
      if (!reader.f64(entity.clock.unix_seconds)) return bad();
      break;
    }
    case 94: {
      if (!reader.f64(entity.clock.monotonic_milliseconds)) return bad();
      break;
    }
    case 100: {
      if (!reader.typed_u32(entity.attachment.attached_source)) return bad();
      break;
    }
    case 101: {
      if (!reader.typed_u32(entity.attachment.petal_owner)) return bad();
      break;
    }
    case 102: {
      if (!reader.typed_u32(entity.segment.segment_leader)) return bad();
      break;
    }
    case 54: {
      std::uint8_t present = 0;
      if (!reader.u8(present) || present > 1) return bad();
      entity.assembler_offer.present = present;
      if (present != 0) {
        if (!reader.u8(entity.assembler_offer.recipe) ||
            !reader.varuint(entity.assembler_offer.rarity)) {
          return bad();
        }
      }
      break;
    }
    case 117: {
      entity.unique_cooldowns.clear();
      std::uint32_t previous = 0;
      for (;;) {
        bool finished = false;
        if (!detail::indexed_tag(reader, previous, max_unique_cooldowns, finished)) return bad();
        if (finished) break;
        UniqueCooldown cooldown;
        cooldown.index = previous;
        if (!reader.varuint64(cooldown.expires_at)) return bad();
        entity.unique_cooldowns.push_back(cooldown);
      }
      break;
    }
    default: {
      // No entity destination in this store: keep the payload verbatim.
      ExtraField extra;
      extra.id = field.id;
      extra.payload.assign(field.payload.begin(), field.payload.end());
      entity.extra_fields.push_back(std::move(extra));
      return true;
    }
  }
  if (component != 0) detail::mark_component(entity, component);
  return done();
}

// Applies one decoded entity record to the store. Full records install the
// minimal radius+transform geometry; sparse records install their fields.
inline bool apply_entity(const SnapshotEntity& source, EntityStore& store, std::string& error) {
  EntityState& entity = store.upsert(source.handle);
  entity.arriving = source.arriving;

  for (const std::uint32_t id : source.components) detail::mark_component(entity, id);

  if (source.full) {
    SnapshotReader reader(source.geometry);
    std::uint8_t radius_flags = 0;
    float radius = 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    std::uint32_t parent = 0;
    std::uint16_t angle = 0;
    if (!reader.u8(radius_flags) || !reader.f32(radius) || !reader.f32(x) || !reader.f32(y) ||
        !reader.typed_u32(parent) || !reader.u16le(angle) || reader.remaining() != 0) {
      error = "full entity geometry: invalid payload";
      return false;
    }
    entity.radius.flags = radius_flags;
    entity.radius.radius = radius;
    entity.transform.x = x;
    entity.transform.y = y;
    entity.transform.angle = angle;
    entity.transform.parent = parent;
    entity.transform.qx = static_cast<std::int32_t>(std::llround(static_cast<double>(x) * 16.0));
    entity.transform.qy = static_cast<std::int32_t>(std::llround(static_cast<double>(y) * 16.0));
    detail::mark_component(entity, 4);
    detail::mark_component(entity, 7);
  }

  for (const auto& field : source.fields) {
    if (!install_field(entity, field, error)) return false;
  }
  return true;
}

// Applies a decoded world snapshot: deletions first, then entity records.
inline bool apply_world_snapshot(const WorldSnapshot& snapshot, EntityStore& store,
                                 std::string& error) {
  for (const std::uint32_t handle : snapshot.deleted) store.remove(handle);
  for (const auto& entity : snapshot.entities) {
    if (!apply_entity(entity, store, error)) return false;
  }
  return true;
}

}  // namespace florr::client::world
