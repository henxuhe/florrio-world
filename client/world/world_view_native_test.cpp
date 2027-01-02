// Native unit test for client/world/world_view.hpp (exception-free, g++).

#include "world_view.hpp"

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace florr::client::world;

std::size_t failures = 0;
std::size_t checks = 0;

void check(bool condition, const std::string& message) {
  ++checks;
  if (!condition) {
    ++failures;
    std::cerr << "FAIL " << message << "\n";
  }
}

void mark(EntityState& entity, std::initializer_list<std::uint32_t> components) {
  for (auto id : components) {
    if (id >= 1 && id <= 32) entity.component_mask |= (1u << (id - 1));
  }
}

}  // namespace

int main() {
  EntityStore store;

  // Entity 1: petal on layer 5, with transform/radius/style/health/petal/name.
  {
    auto& entity = store.upsert(0x8001);
    mark(entity, {1, 3, 4, 6, 7, 15});
    entity.transform.x = 1.5f;
    entity.transform.y = -2.25f;
    entity.transform.angle = 100;
    entity.transform.parent = 0x8002;
    entity.radius.flags = 3;
    entity.radius.radius = 12.0f;
    entity.style.render_layer = 5;
    entity.style.render_flags = 2;
    entity.health.health = 80;
    entity.health.shield = 4;
    entity.health.flags = 1;
    entity.petal.flags = 1;
    entity.petal.descriptor = {7, 3};
    entity.name.name = "tester";
  }

  // Entity 2: mob on layer 1, arriving.
  {
    auto& entity = store.upsert(0x4002);
    mark(entity, {4, 6, 7, 17});
    entity.arriving = true;
    entity.transform.x = 10.0f;
    entity.transform.y = 20.0f;
    entity.style.render_layer = 1;
    entity.radius.radius = 25.0f;
    entity.mob.descriptor = {12, 2};
    entity.mob.flags = 5;
  }

  // Entity 3: player on layer 1 (same layer as entity 2 -> handle order).
  {
    auto& entity = store.upsert(0x8003);
    mark(entity, {2, 4, 6, 7, 13});
    entity.player.flower_flags = 9;
    entity.player.flower_skin = 4;
    entity.player.gaze = 6;
    entity.style.render_layer = 1;
    entity.style.render_flags = 1;
    entity.transform.x = -5.0f;
    entity.transform.y = 0.5f;
    entity.transform.angle = 65535;
    entity.radius.radius = 25.0f;
    entity.view.follow = 0x8003;
    entity.view.camera_x = 3.0f;
    entity.view.camera_y = 4.0f;
    entity.view.zoom = 1.25f;
    entity.view.flags = 2;
    entity.view.camera_initialized = true;
    entity.view.split_handles = {0x8001, 0x4002};
  }

  const auto view = collect_view(store);
  check(view.size() == 3, "view size");

  // Sorted by render_layer, then handle: 0x4002 (layer 1), 0x8003 (layer 1),
  // 0x8001 (layer 5).
  check(view[0].handle == 0x4002, "first entity is mob");
  check(view[1].handle == 0x8003, "second entity is player");
  check(view[2].handle == 0x8001, "third entity is petal");

  // Mob entity fields.
  check(view[0].arriving, "mob arriving");
  check(view[0].has_transform && view[0].x == 10.0f && view[0].y == 20.0f, "mob transform");
  check(view[0].has_radius && view[0].radius == 25.0f, "mob radius");
  check(view[0].has_mob && view[0].mob.type == 12 && view[0].mob.rarity == 2, "mob descriptor");
  check(!view[0].has_petal, "mob has no petal");
  check(!view[0].has_name, "mob has no name");

  // Player entity fields.
  check(view[1].has_transform && view[1].angle == 65535, "player angle");
  check(view[1].flower_flags == 9 && view[1].flower_skin == 4 && view[1].gaze == 6,
        "player fields");
  check(view[1].is_view && view[1].camera_initialized, "player view");
  check(view[1].camera_x == 3.0f && view[1].camera_y == 4.0f && view[1].zoom == 1.25f,
        "player camera");
  check(view[1].follow == 0x8003 && view[1].view_flags == 2, "player follow/flags");
  check(view[1].split_handles.size() == 2 && view[1].split_handles[0] == 0x8001 &&
            view[1].split_handles[1] == 0x4002,
        "player split handles");

  // Petal entity fields.
  check(view[2].has_petal && view[2].petal.type == 7 && view[2].petal.rarity == 3,
        "petal descriptor");
  check(view[2].health == 80 && view[2].shield == 4 && view[2].health_flags == 1,
        "petal health");
  check(view[2].has_name && view[2].name == "tester", "petal name");
  check(view[2].has_transform && view[2].parent == 0x8002, "petal parent");
  check(view[2].render_layer == 5 && view[2].render_flags == 2, "petal style");
  check(view[2].has_radius && view[2].radius_flags == 3 && view[2].radius == 12.0f,
        "petal radius");

  // Empty store -> empty view.
  EntityStore empty;
  check(collect_view(empty).empty(), "empty store view");

  // Removal removes from the view.
  store.remove(0x8001);
  const auto after = collect_view(store);
  check(after.size() == 2 && after[0].handle == 0x4002 && after[1].handle == 0x8003,
        "view after removal");

  std::cout << "world view test: " << checks << " checks, " << failures << " failures\n";
  return failures == 0 ? 0 : 1;
}
