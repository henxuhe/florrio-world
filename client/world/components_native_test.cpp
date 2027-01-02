// Native unit test for client/world/components.hpp.
//
// Exercises the entity store, full geometry installation and every sparse
// field payload shape documented in docs/protocol/projection.md and
// docs/protocol/projection-fields.json. Payloads are built by hand; this is a
// specification test, not a capture test.

#include "components.hpp"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

namespace {

using florr::client::wire::rotl32;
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

struct Writer {
  std::vector<std::uint8_t> bytes;

  void u8(std::uint8_t value) { bytes.push_back(value); }
  void u16(std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xff));
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
  }
  void raw_u32(std::uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
  }
  void typed_u32(std::uint32_t value) { raw_u32(rotl32(value, 17)); }
  void f32(float value) { raw_u32(std::bit_cast<std::uint32_t>(value)); }
  void f64(double value) {
    const std::uint64_t raw = std::bit_cast<std::uint64_t>(value);
    for (int i = 0; i < 8; ++i) bytes.push_back(static_cast<std::uint8_t>(raw >> (8 * i)));
  }
  void varuint(std::uint32_t value) {
    while (value >= 0x80) {
      bytes.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
      value >>= 7;
    }
    bytes.push_back(static_cast<std::uint8_t>(value));
  }
  void varuint64(std::uint64_t value) {
    while (value >= 0x80) {
      bytes.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
      value >>= 7;
    }
    bytes.push_back(static_cast<std::uint8_t>(value));
  }
  void cstring(const char* text) {
    while (*text != '\0') bytes.push_back(static_cast<std::uint8_t>(*text++));
    bytes.push_back(0);
  }
};

SnapshotField make_field(std::uint32_t id, FieldType type, const Writer& writer) {
  return SnapshotField{id, type, std::span<const std::uint8_t>(writer.bytes.data(), writer.bytes.size())};
}

SnapshotField make_field(std::uint32_t id, FieldType type, const std::vector<std::uint8_t>& bytes) {
  return SnapshotField{id, type, std::span<const std::uint8_t>(bytes.data(), bytes.size())};
}

void test_full_entity() {
  Writer geometry;
  geometry.u8(3);          // radius_flags
  geometry.f32(10.5f);     // radius
  geometry.f32(1.5f);      // x
  geometry.f32(-2.5f);     // y
  geometry.typed_u32(0x1234);  // parent
  geometry.u16(123);       // angle

  SnapshotEntity source;
  source.handle = 5;
  source.full = true;
  source.arriving = true;
  source.components = {4, 7};
  source.geometry = std::span<const std::uint8_t>(geometry.bytes.data(), geometry.bytes.size());

  EntityStore store;
  std::string error;
  CHECK(apply_entity(source, store, error), "full entity installs");
  const EntityState* entity = store.find(5);
  CHECK(entity != nullptr, "entity stored");
  if (entity != nullptr) {
    CHECK(entity->arriving, "arriving flag");
    CHECK(entity->has_component(4) && entity->has_component(7), "full component bits");
    CHECK(entity->radius.flags == 3, "radius flags");
    CHECK(entity->radius.radius == 10.5f, "radius value");
    CHECK(entity->transform.x == 1.5f && entity->transform.y == -2.5f, "transform position");
    CHECK(entity->transform.parent == 0x1234, "transform parent");
    CHECK(entity->transform.angle == 123, "transform angle");
  }
}

void test_sparse_fields() {
  Writer health, shield, health_flags;
  health.u8(200);
  shield.u8(15);
  health_flags.u8(3);

  Writer gaze, flower_flags, mana, talents, orbit_speed, equipment, selected_loadout;
  gaze.u8(1);
  flower_flags.varuint(12345);
  mana.u8(77);
  for (std::uint8_t i = 0; i < 14; ++i) talents.u8(i);
  orbit_speed.f32(1.25f);
  // Equipment indexed stream: slot 1 -> type 3 rarity 5, slot 3 -> type 0,
  // terminator 1.
  equipment.varuint(0);
  equipment.varuint(3);
  equipment.u8(5);
  equipment.varuint(3);
  equipment.varuint(0);
  equipment.varuint(1);
  selected_loadout.u8(2);

  Writer petal_flags, petal_descriptor, radius;
  petal_flags.u8(9);
  petal_descriptor.varuint(7);
  petal_descriptor.u8(4);
  radius.f32(3.5f);

  Writer slot_counter, slot_recharge, slot_health, slot_index, slot_flags, slot_petals;
  slot_counter.varuint(10);
  slot_recharge.varuint(20);
  slot_health.u8(30);
  slot_index.u8(40);
  slot_flags.u8(50);
  slot_petals.varuint(0);
  slot_petals.typed_u32(0x1234);
  slot_petals.varuint(0);
  slot_petals.typed_u32(0x5678);
  slot_petals.varuint(1);

  Writer render_layer, render_flags, pos_x, pos_y, angle;
  render_layer.u8(5);
  render_flags.u8(6);
  pos_x.f32(1.5f);
  pos_y.f32(-2.5f);
  angle.u16(123);

  Writer loot_flags, loot_descriptor, loot_count;
  loot_flags.u8(1);
  loot_descriptor.varuint(0);
  loot_descriptor.varuint(7);
  loot_descriptor.u8(2);
  loot_count.varuint(5);

  Writer unix_seconds, monotonic_milliseconds, mob_state, map_resource;
  unix_seconds.f64(1700000000.0);
  monotonic_milliseconds.f64(123456.5);
  mob_state.u8(4);
  map_resource.varuint(16);
  map_resource.varuint(999);

  Writer view_follow, death_source, camera_x, camera_y, view_zoom, view_flags;
  view_follow.typed_u32(0x1111);
  death_source.varuint(1);
  death_source.varuint(3);
  death_source.u8(6);
  camera_x.f32(10.0f);
  camera_y.f32(20.0f);
  view_zoom.f32(0.75f);
  view_flags.u8(1);

  Writer effect_flags, petal_reload_multiplier, status_labels;
  effect_flags.u16(0x1234);
  petal_reload_multiplier.f32(0.5f);
  status_labels.varuint(0);
  status_labels.u8(1);
  status_labels.varuint(2);
  status_labels.varuint(4);
  status_labels.u8(50);
  status_labels.varuint(9);
  status_labels.varuint(3);
  status_labels.u8(1);
  status_labels.varuint(0);
  status_labels.varuint(7);
  status_labels.u8(11);
  status_labels.u8(22);
  status_labels.varuint(5);
  status_labels.varuint(1);

  Writer name, name_metadata, web_flags, mob_descriptor, mob_flags, portal_color;
  name.cstring("Flower");
  name_metadata.cstring("meta");
  web_flags.u8(2);
  mob_descriptor.varuint(5);
  mob_descriptor.u8(1);
  mob_flags.u8(7);
  portal_color.u8(1);
  portal_color.u8(2);
  portal_color.u8(3);

  Writer projectile_type, projectile_flags, attached_source, petal_owner, segment_leader;
  projectile_type.varuint(300);
  projectile_flags.u8(8);
  attached_source.typed_u32(0x2222);
  petal_owner.typed_u32(0x3333);
  segment_leader.typed_u32(0x4444);

  Writer assembler_offer, unique_cooldowns, extra_field;
  assembler_offer.u8(1);
  assembler_offer.u8(9);
  assembler_offer.varuint(3);
  unique_cooldowns.varuint(0);
  unique_cooldowns.varuint64(1000);
  unique_cooldowns.varuint(0);
  unique_cooldowns.varuint64(2000);
  unique_cooldowns.varuint(1);
  extra_field.bytes = {0x00, 0x61, 0x00, 0x01};

  SnapshotEntity source;
  source.handle = 9;
  source.fields = {
      make_field(1, FieldType::u8, health),
      make_field(2, FieldType::u8, shield),
      make_field(3, FieldType::u8, health_flags),
      make_field(6, FieldType::u8, gaze),
      make_field(8, FieldType::varuint, flower_flags),
      make_field(11, FieldType::u8, mana),
      make_field(12, FieldType::bytes14, talents),
      make_field(13, FieldType::f32, orbit_speed),
      make_field(14, FieldType::equipment, equipment),
      make_field(15, FieldType::u8, selected_loadout),
      make_field(17, FieldType::u8, petal_flags),
      make_field(18, FieldType::descriptor, petal_descriptor),
      make_field(20, FieldType::f32, radius),
      make_field(21, FieldType::varuint, slot_counter),
      make_field(22, FieldType::varuint, slot_recharge),
      make_field(23, FieldType::u8, slot_health),
      make_field(24, FieldType::u8, slot_index),
      make_field(25, FieldType::u8, slot_flags),
      make_field(26, FieldType::indexed_handles8, slot_petals),
      make_field(27, FieldType::u8, render_layer),
      make_field(28, FieldType::u8, render_flags),
      make_field(29, FieldType::f32, pos_x),
      make_field(30, FieldType::f32, pos_y),
      make_field(32, FieldType::u16le, angle),
      make_field(33, FieldType::u8, loot_flags),
      make_field(34, FieldType::loot_descriptor, loot_descriptor),
      make_field(35, FieldType::varuint, loot_count),
      make_field(92, FieldType::f64, unix_seconds),
      make_field(94, FieldType::f64, monotonic_milliseconds),
      make_field(38, FieldType::u8, mob_state),
      make_field(40, FieldType::pair, map_resource),
      make_field(44, FieldType::typed_u32, view_follow),
      make_field(45, FieldType::death_source, death_source),
      make_field(47, FieldType::f32, camera_x),
      make_field(50, FieldType::f32, camera_y),
      make_field(51, FieldType::f32, view_zoom),
      make_field(52, FieldType::u8, view_flags),
      make_field(53, FieldType::u16le, effect_flags),
      make_field(55, FieldType::f32, petal_reload_multiplier),
      make_field(56, FieldType::status_labels, status_labels),
      make_field(58, FieldType::string, name),
      make_field(59, FieldType::string, name_metadata),
      make_field(60, FieldType::u8, web_flags),
      make_field(61, FieldType::descriptor, mob_descriptor),
      make_field(62, FieldType::u8, mob_flags),
      make_field(70, FieldType::rgb, portal_color),
      make_field(88, FieldType::varuint, projectile_type),
      make_field(89, FieldType::u8, projectile_flags),
      make_field(100, FieldType::typed_u32, attached_source),
      make_field(101, FieldType::typed_u32, petal_owner),
      make_field(102, FieldType::typed_u32, segment_leader),
      make_field(54, FieldType::assembler_offer, assembler_offer),
      make_field(117, FieldType::unique_cooldowns, unique_cooldowns),
      make_field(72, FieldType::indexed_string, extra_field),
  };

  EntityStore store;
  std::string error;
  CHECK(apply_entity(source, store, error), "all sparse fields install");
  const EntityState* entity = store.find(9);
  CHECK(entity != nullptr, "sparse entity stored");
  if (entity == nullptr) return;

  CHECK(entity->health.health == 200 && entity->health.shield == 15 && entity->health.flags == 3,
        "health component");
  CHECK(entity->player.gaze == 1 && entity->player.flower_flags == 12345 &&
            entity->player.mana == 77 && entity->player.orbit_speed == 1.25f &&
            entity->player.selected_loadout == 2,
        "player scalars");
  CHECK(entity->player.talents[0] == 0 && entity->player.talents[13] == 13, "talents bytes");
  CHECK(entity->player.equipment[0].type == 3 && entity->player.equipment[0].rarity == 5,
        "equipment slot 1");
  CHECK(entity->player.equipment[1].type == 0, "equipment slot 2 untouched");
  CHECK(entity->player.equipment[2].type == 0, "equipment slot 3 zero type");
  CHECK(entity->petal.flags == 9 && entity->petal.descriptor.type == 7 &&
            entity->petal.descriptor.rarity == 4,
        "petal component");
  CHECK(entity->radius.radius == 3.5f, "radius sparse");
  CHECK(entity->recharge.slot_counter == 10 && entity->recharge.slot_recharge == 20 &&
            entity->recharge.slot_health == 30 && entity->recharge.slot_index == 40 &&
            entity->recharge.slot_flags == 50,
        "recharge scalars");
  CHECK(entity->recharge.slot_petals[0] == 0x1234 && entity->recharge.slot_petals[1] == 0x5678,
        "slot petals handles");
  CHECK(entity->style.render_layer == 5 && entity->style.render_flags == 6, "style");
  CHECK(entity->transform.x == 1.5f && entity->transform.y == -2.5f &&
            entity->transform.angle == 123,
        "transform sparse");
  CHECK(entity->loot.flags == 1 && entity->loot.descriptor_variant == 0 &&
            entity->loot.descriptor_type == 7 && entity->loot.descriptor_rarity == 2 &&
            entity->loot.count == 5,
        "loot component");
  CHECK(entity->clock.unix_seconds == 1700000000.0 &&
            entity->clock.monotonic_milliseconds == 123456.5,
        "clock fields");
  CHECK(entity->mob_state.state == 4, "mob state");
  CHECK(entity->region.kind == 16 && entity->region.seed == 999, "region pair");
  CHECK(entity->view.follow == 0x1111 && entity->view.death_source.variant == 1 &&
            entity->view.death_source.mob == 3 && entity->view.death_source.rarity == 6 &&
            entity->view.camera_x == 10.0f && entity->view.camera_y == 20.0f &&
            entity->view.zoom == 0.75f && entity->view.flags == 1,
        "view component");
  CHECK(entity->effects.effect_flags == 0x1234 && entity->effects.petal_reload_multiplier == 0.5f,
        "effects scalars");
  CHECK(entity->effects.status_labels.size() == 2, "two status labels");
  if (entity->effects.status_labels.size() == 2) {
    CHECK(entity->effects.status_labels[0].slot == 1 &&
              entity->effects.status_labels[0].variant == 2 &&
              entity->effects.status_labels[0].kind == 4 &&
              entity->effects.status_labels[0].extra1 == 50 &&
              entity->effects.status_labels[0].number == 9,
          "talent status label");
    CHECK(entity->effects.status_labels[1].slot == 3 &&
              entity->effects.status_labels[1].variant == 0 &&
              entity->effects.status_labels[1].kind == 7 &&
              entity->effects.status_labels[1].extra1 == 11 &&
              entity->effects.status_labels[1].extra2 == 22 &&
              entity->effects.status_labels[1].number == 5,
          "petal status label");
  }
  CHECK(entity->name.name == "Flower" && entity->name.metadata == "meta", "name component");
  CHECK(entity->web.flags == 2, "web flags");
  CHECK(entity->mob.descriptor.type == 5 && entity->mob.descriptor.rarity == 1 &&
            entity->mob.flags == 7,
        "mob component");
  CHECK(entity->portal.r == 1 && entity->portal.g == 2 && entity->portal.b == 3, "portal color");
  CHECK(entity->projectile.type == 300 && entity->projectile.flags == 8, "projectile");
  CHECK(entity->attachment.attached_source == 0x2222 && entity->attachment.petal_owner == 0x3333,
        "attachment");
  CHECK(entity->segment.segment_leader == 0x4444, "segment");
  CHECK(entity->assembler_offer.present == 1 && entity->assembler_offer.recipe == 9 &&
            entity->assembler_offer.rarity == 3,
        "assembler offer");
  CHECK(entity->unique_cooldowns.size() == 2, "two unique cooldowns");
  if (entity->unique_cooldowns.size() == 2) {
    CHECK(entity->unique_cooldowns[0].index == 1 && entity->unique_cooldowns[0].expires_at == 1000,
          "first cooldown");
    CHECK(entity->unique_cooldowns[1].index == 2 && entity->unique_cooldowns[1].expires_at == 2000,
          "second cooldown");
  }
  CHECK(entity->extra_fields.size() == 1 && entity->extra_fields[0].id == 72 &&
            entity->extra_fields[0].payload.size() == 4,
        "unmapped field kept raw");

  for (const std::uint32_t component : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u, 13u, 14u,
                                        15u, 16u, 17u, 20u, 24u, 27u, 28u}) {
    CHECK(entity->has_component(component), "component bit set");
  }
}

void test_generation_and_deletion() {
  EntityStore store;
  store.upsert(5).health.health = 1;
  CHECK(store.size() == 1, "one entity");

  // New generation for the same slot replaces the old entity.
  store.upsert(5u | (1u << 15)).health.health = 2;
  CHECK(store.size() == 1, "slot reuse replaces old generation");
  CHECK(store.find(5) == nullptr, "old generation gone");
  CHECK(store.find(5u | (1u << 15)) != nullptr, "new generation present");

  // Deletion must match the full generation.
  CHECK(!store.remove(5), "stale deletion ignored");
  CHECK(store.size() == 1, "stale deletion keeps entity");
  CHECK(store.remove(5u | (1u << 15)), "current deletion removes entity");
  CHECK(store.size() == 0, "store empty");
}

void test_apply_world_snapshot() {
  EntityStore store;
  store.upsert(6).health.health = 1;
  store.upsert(0x8005u).health.health = 2;

  Writer health;
  health.u8(99);
  SnapshotEntity entity;
  entity.handle = 5;
  entity.fields = {make_field(1, FieldType::u8, health)};

  WorldSnapshot snapshot;
  snapshot.deleted = {0x8005u, 6u | (1u << 15)};  // second is stale, must be ignored
  snapshot.entities = {entity};

  std::string error;
  CHECK(apply_world_snapshot(snapshot, store, error), "snapshot applies");
  CHECK(store.find(0x8005u) == nullptr, "deleted generation removed");
  CHECK(store.find(6) != nullptr, "stale deletion ignored by snapshot");
  const EntityState* installed = store.find(5);
  CHECK(installed != nullptr && installed->health.health == 99, "sparse entity installed");
}

void test_rejections() {
  EntityStore store;
  std::string error;

  // Descriptor with nonzero type but missing rarity byte.
  Writer truncated_descriptor;
  truncated_descriptor.varuint(5);
  SnapshotEntity bad_descriptor;
  bad_descriptor.handle = 1;
  bad_descriptor.fields = {make_field(18, FieldType::descriptor, truncated_descriptor)};
  CHECK(!apply_entity(bad_descriptor, store, error), "reject truncated descriptor");

  // Trailing bytes after a u8 payload.
  std::vector<std::uint8_t> trailing = {1, 2};
  SnapshotEntity bad_trailing;
  bad_trailing.handle = 2;
  bad_trailing.fields = {make_field(1, FieldType::u8, trailing)};
  CHECK(!apply_entity(bad_trailing, store, error), "reject trailing payload bytes");

  // Full geometry with the wrong size.
  std::vector<std::uint8_t> short_geometry(18, 0);
  SnapshotEntity bad_geometry;
  bad_geometry.handle = 3;
  bad_geometry.full = true;
  bad_geometry.components = {4, 7};
  bad_geometry.geometry = std::span<const std::uint8_t>(short_geometry.data(), short_geometry.size());
  CHECK(!apply_entity(bad_geometry, store, error), "reject short full geometry");

  // Equipment stream with a non-terminated slot.
  Writer bad_equipment;
  bad_equipment.varuint(0);
  bad_equipment.varuint(3);  // type, missing rarity
  SnapshotEntity bad_equipment_entity;
  bad_equipment_entity.handle = 4;
  bad_equipment_entity.fields = {make_field(14, FieldType::equipment, bad_equipment)};
  CHECK(!apply_entity(bad_equipment_entity, store, error), "reject truncated equipment");
}

}  // namespace

int main() {
  test_full_entity();
  test_sparse_fields();
  test_generation_and_deletion();
  test_apply_world_snapshot();
  test_rejections();
  std::printf("components test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
