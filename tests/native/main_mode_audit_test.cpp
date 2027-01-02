#include "world/world_instance.hpp"
#include "sim/player_input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace core = florr::core;
namespace sim = florr::sim;
namespace w = florr::world;

void check(bool value, const std::string& message) {
  if (!value) throw std::runtime_error(message);
}

std::shared_ptr<const w::WorldCatalog> catalog() {
  static const auto result = std::make_shared<const w::WorldCatalog>(
      w::WorldCatalog::load(std::string(WORLD_SOURCE_ROOT) + "/data/catalog/catalog.json"));
  return result;
}

w::GardenMap fixture_map(const std::string& map_id, const char* collision = "[]") {
  return w::GardenMap::load_from_text(
      R"({"schema":"world.compiled-map/1","mapId":")" + map_id + R"(",
      "source":{"sha256":"main-mode-audit"},"grid":{"width":100,"height":100,"tileWidth":64},
      "bounds":{"minX":0,"minY":0,"maxX":6400,"maxY":6400},
      "playableRegion":{"minX":0,"minY":0,"maxX":6400,"maxY":6400},
      "spawn":[3000,3000],"collision":)" + std::string(collision) + R"(,"spawnAreas":[],"checkpoints":[],"warps":[],
      "respawnAreas":[{"x":2900,"y":2900,"width":200,"height":200,"center":[3000,3000],
                      "shape":{"kind":"rectangle","points":[[2900,2900],[3100,2900],[3100,3100],[2900,3100]]}}]})");
}

const sim::PlayerRecord& player(const w::WorldInstance& world, unsigned account = 1) {
  return *world.players().find_account(core::AccountId(account));
}
core::Vec2 center(const w::WorldInstance& world, unsigned account = 1) {
  return world.bodies().find(player(world, account).body)->position;
}
void move_to(w::WorldInstance& world, core::EntityId id, core::Vec2 point) {
  world.bodies().find(id)->position = point;
  world.profile(id)->previous_position = point;
}
void steps(w::WorldInstance& world, unsigned count) { while (count--) world.step(.05); }

std::unique_ptr<w::WorldInstance> make_world(w::Loadout loadout = {}, w::TalentSet talents = {},
                                          const char* collision = "[]") {
  auto world = std::make_unique<w::WorldInstance>(core::WorldInstanceId(201), fixture_map("fixture", collision), 42, catalog());
  world->enqueue_loadout(core::AccountId(1), loadout);
  world->enqueue_talents(core::AccountId(1), talents);
  world->enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world->enqueue_fixture("empty");
  world->step(.05);
  auto* body = world->profile(player(*world).body);
  body->status.invulnerable_until = 0;
  body->armor = 0;
  return world;
}

std::unique_ptr<w::WorldInstance> make_two_player_world(w::Loadout first, w::Loadout second) {
  auto world = std::make_unique<w::WorldInstance>(core::WorldInstanceId(202), fixture_map("garden"), 42, catalog());
  world->set_squad_handler([](core::AccountId) { return std::vector{core::AccountId(1), core::AccountId(2)}; });
  world->enqueue_loadout(core::AccountId(1), first);
  world->enqueue_loadout(core::AccountId(2), second);
  world->enqueue_join(core::AccountId(1), core::ConnectionId(1));
  world->enqueue_join(core::AccountId(2), core::ConnectionId(2));
  world->enqueue_fixture("empty");
  world->step(.05);
  for (unsigned account = 1; account <= 2; ++account) {
    const auto id = player(*world, account).body;
    auto* value = world->profile(id);
    value->status.invulnerable_until = 0;
    value->armor = 0;
    move_to(*world, id, {3000.0 + (account - 1) * 400.0, 3000});
  }
  return world;
}

w::PetalStateView slot(const w::WorldInstance& world, std::size_t loadout_slot, unsigned account = 1) {
  for (const auto& state : world.petal_states())
    if (state.owner_life == player(world, account).life && state.loadout_slot == loadout_slot) return state;
  throw std::runtime_error("missing petal slot " + std::to_string(loadout_slot));
}

void attack_once(w::WorldInstance& world) {
  static std::uint32_t sequence = 0;
  ++sequence;
  check(world.enqueue_input(core::ConnectionId(1), player(world).life,
        {sequence, static_cast<std::uint8_t>(sim::input_attack_bit), 0, 0, 255, 1}), "attack input accepted");
}
void action(w::WorldInstance& world, std::uint8_t buttons) {
  static std::uint32_t sequence = 0;
  ++sequence;
  check(world.enqueue_input(core::ConnectionId(1), player(world).life,
        {sequence, static_cast<std::uint8_t>(sim::input_baseline_bit | buttons), 0, 0, 255, 1}), "input accepted");
  world.step(.05);
}
double phase_delta(double before, double after) {
  double d = after - before;
  while (d < -3.141592653589793) d += 6.283185307179586;
  while (d > 3.141592653589793) d -= 6.283185307179586;
  return d;
}
const w::TalentSet high_health{99};

void pincer_rarity_scaling() {
  struct Case { w::Rarity target; double expected; const char* label; };
  const Case cases[] = {{w::Rarity::unusual, .1, "one lower"}, {w::Rarity::rare, .2, "equal"}, {w::Rarity::epic, .575, "one higher"}};
  for (const auto& c : cases) {
    auto world = make_world();
    const auto point = center(*world) + core::Vec2{200, 0};
    const auto petal = world->spawn_entity(w::EntityKind::petal, "contact pincer", point, 3, 100,
                                            player(*world).account, player(*world).life);
    {
      auto* value = world->profile(petal);
      value->petal = w::Petal::pincer;
      value->rarity = w::Rarity::rare;
      value->orbit = true;
      value->damage = 1;
      value->health = value->max_health = 100;
      value->slow_on_hit = .5;
      value->slow_seconds = .75;
    }
    const auto dummy = world->spawn_mob(w::Mob::rock, point, 5, 100000);
    auto* target = world->profile(dummy);
    target->rarity = c.target;
    target->damage = 0;
    target->armor = 0;
    world->step(.05);
    target = world->profile(dummy);
    check(std::abs(target->status.slow_factor - c.expected) < 1e-9,
          std::string("pincer target ") + c.label + " slow factor " + std::to_string(target->status.slow_factor));
  }
}

void heavy_rotation_slowdown() {
  auto measure = [](w::Loadout loadout) {
    auto world = make_world(loadout);
    steps(*world, 12);
    const auto before = slot(*world, 0).phase;
    world->step(.05);
    const auto after = slot(*world, 0).phase;
    return std::tuple{world->player_stats(player(*world).life).orbit_speed_multiplier, phase_delta(before, after)};
  };
  w::Loadout plain{}, heavy{};
  plain[0] = {w::Petal::basic, w::Rarity::common};
  heavy[0] = {w::Petal::basic, w::Rarity::common};
  heavy[1] = {w::Petal::heavy, w::Rarity::rare};
  const auto [plain_mult, plain_delta] = measure(plain);
  const auto [heavy_mult, heavy_delta] = measure(heavy);
  check(plain_mult > .99 && plain_mult < 1.01, "baseline orbit speed multiplier " + std::to_string(plain_mult));
  check(heavy_mult < plain_mult - .1, "heavy reduces orbit speed multiplier " + std::to_string(heavy_mult));
  check(heavy_delta < plain_delta - 1e-4, "heavy reduces orbit phase advance");
}

void web_does_not_slow_shell() {
  for (const auto kind : {w::Petal::web, w::Petal::electric_web}) {
    auto world = make_world();
    const auto point = center(*world) + core::Vec2{200, 0};
    const auto shell = world->spawn_mob_from_catalog(w::Mob::shell, w::Rarity::common, point);
    world->profile(shell)->damage = 0;
    world->spawn_ground_petal(kind, w::Rarity::common, point, 60, 5, 0, player(*world).life);
    world->step(.05);
    world->step(.05);
    check(world->profile(shell)->status.web_slow_factor > .99, "shell immune to web slow");
  }
}

void sponge_ignores_relic_shared_damage() {
  w::Loadout first{}, second{};
  first[0] = {w::Petal::relic, w::Rarity::common};
  second[0] = {w::Petal::relic, w::Rarity::common};
  second[1] = {w::Petal::sponge, w::Rarity::common};
  auto world = make_two_player_world(first, second);
  steps(*world, 12);
  const auto body1 = player(*world, 1).body;
  const auto body2 = player(*world, 2).body;
  core::EntityId sponge2;
  for (const auto& state : world->petal_states())
    if (state.owner_life == player(*world, 2).life && state.kind == w::Petal::sponge) sponge2 = state.entity;
  check(sponge2.valid(), "second player sponge materialized");
  const auto shot = world->spawn_entity(w::EntityKind::projectile, "hostile shot", center(*world, 1), 2, 1);
  {
    auto* value = world->profile(shot);
    value->petal = w::Petal::missile;
    value->hostile = true;
    value->damage = 100;
    value->lifetime = world->elapsed() + 1;
  }
  world->step(.05);
  int sponge_absorbs = 0, splits = 0;
  double damage1 = 0, damage2 = 0;
  for (const auto& event : world->events()) {
    if (const auto* absorbed = event.get<w::event::DamageAbsorbed>()) {
      if (absorbed->method == w::event::DamageAbsorbed::Method::sponge && event.entity == sponge2) ++sponge_absorbs;
    }
    if (const auto* change = event.get<w::event::HealthChange>()) {
      if (event.entity == body1 && change->delta < 0) damage1 -= change->delta;
      if (event.entity == body2 && change->delta < 0) damage2 -= change->delta;
    }
    if (event.is<w::event::PsionicSplit>()) ++splits;
  }
  check(splits == 1, "relic shared damage split occurred");
  check(sponge_absorbs == 0, "sponge does not absorb relic shared damage");
  check(damage1 > 30 && damage2 > 30, "both relic holders take shared damage");
}

void salt_reflect_keeps_damage_kind() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::salt, w::Rarity::unusual};
  auto world = make_world(loadout);
  steps(*world, 12);
  const auto point = center(*world);
  const auto mob = world->spawn_entity(w::EntityKind::mob, "spider mecha", point, 20, 1e6);
  {
    auto* value = world->profile(mob);
    value->mob = w::Mob::spider_mecha;
    value->rarity = w::Rarity::common;
    value->damage = 100;
    value->armor = 0;
    value->health = value->max_health = 1e6;
  }
  world->step(.05);
  bool reflected = false;
  for (const auto& event : world->events()) {
    if (const auto* health = event.get<w::event::HealthChange>()) {
      if (event.entity == mob && health->hit.cause == w::DamageCause::salt_reflect) {
        check(health->hit.kind == w::DamageKind::lightning, "salt keeps incoming lightning kind");
        reflected = true;
      }
    }
  }
  check(reflected, "salt reflected the lightning hit");
}

void shovel_blocks_only_surface_worm_damage() {
  auto run = [](bool burrow) {
    auto world = make_world();
    const auto pbody = player(*world).body;
    auto* body_profile = world->profile(pbody);
    body_profile->health = body_profile->max_health = 1e9;
    const auto worm = world->spawn_mob_from_catalog(w::Mob::worm, w::Rarity::common, center(*world));
    world->profile(worm)->damage = 100;
    double damage_taken = 0;
    bool burrow_applied = false;
    for (int i = 0; i < 100; ++i) {
      world->step(.05);
      bool saw_burrow_wait = false;
      for (const auto& event : world->events()) {
        if (event.entity == worm && event.is<w::event::MobBurrowWait>()) saw_burrow_wait = true;
        if (event.entity == pbody) {
          if (const auto* health = event.get<w::event::HealthChange>()) if (health->delta < 0) damage_taken -= health->delta;
        }
      }
      if (burrow && !burrow_applied && saw_burrow_wait) {
        world->profile(pbody)->status.burrow_until = world->elapsed() + 10;
        burrow_applied = true;
      }
    }
    check(!burrow || burrow_applied, "burrow applied while worm underground");
    return damage_taken;
  };
  const double control = run(false);
  const double burrowed = run(true);
  check(control > 0, "surface worm dealt damage");
  check(burrowed == 0, "underground worm cannot damage a burrowed player");
}

void mjolnir_does_not_damage_projectiles() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::mjolnir, w::Rarity::unique};
  auto world = make_world(loadout);
  steps(*world, 12);
  const auto mjolnir = slot(*world, 0).entity;
  check(mjolnir.valid(), "mjolnir materialized");
  const auto body = world->bodies().find(mjolnir)->position;
  move_to(*world, mjolnir, body);
  const auto target = world->spawn_entity(w::EntityKind::projectile, "target missile", body, 15, 100);
  {
    auto* value = world->profile(target);
    value->petal = w::Petal::missile;
    value->hostile = true;
    value->native_projectile_type = 1;
    value->damage = 0;
    value->lifetime = world->elapsed() + 100;
  }
  const double health_before = world->profile(target)->health;
  world->step(.05);
  check(world->profile(target) && world->profile(target)->health == health_before, "mjolnir leaves projectiles untouched");
  for (const auto& event : world->events()) {
    if (const auto* d = event.get<w::event::DamageHit>(); d && (event.entity == target || d->hit.source.entity == mjolnir))
      throw std::runtime_error("mjolnir hit event emitted for projectile");
  }
}

void magic_leaf_regens_mana_while_burrowed() {
  for (bool burrow : {false, true}) {
    w::Loadout loadout{};
    loadout[0] = {w::Petal::magic_leaf, w::Rarity::rare};
    loadout[1] = {w::Petal::shovel, w::Rarity::rare};
    auto world = make_world(loadout);
    steps(*world, 2);
    const auto before = world->view(player(*world).body)->mana;
    for (int i = 0; i < 10; ++i) action(*world, burrow ? sim::input_defend_bit : 0);
    const auto after = world->view(player(*world).body)->mana;
    check(after - before > 4.0, std::string("magic leaf mana regen burrowed=") + (burrow ? "1" : "0") + " gain " + std::to_string(after - before));
    if (burrow) check(world->profile(player(*world).body)->status.burrow_until > world->elapsed(), "shovel burrowed the player");
  }
}

void bandage_allows_body_contact_effects() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::bandage, w::Rarity::rare};
  loadout[1] = {w::Petal::battery, w::Rarity::common};
  auto world = make_world(loadout, high_health);
  steps(*world, 40);
  const auto pbody = player(*world).body;
  auto* p = world->profile(pbody);
  p->health = p->max_health;
  p->status.invulnerable_until = 0;
  p->armor = 0;
  const auto rock = world->spawn_mob(w::Mob::rock, center(*world), 40, 1e9);
  auto* mob = world->profile(rock);
  mob->damage = 5000;
  mob->armor = 0;
  mob->radius = 40;
  int arcs = 0, damage_events = 0;
  double min_hp_undead = 1e9;
  bool saw_undead = false;
  for (int tick = 0; tick < 10; ++tick) {
    auto* body = world->profile(pbody);
    if (!body) break;
    body->status.invulnerable_until = 0;
    world->bodies().find(pbody)->position = world->bodies().find(rock)->position;
    const auto cursor = world->event_cursor();
    world->step(.05);
    for (auto it = world->events_after(cursor); it != world->events().end(); ++it) {
      if (it->is<w::event::LightningArc>()) ++arcs;
      if (const auto* health = it->get<w::event::HealthChange>(); health && health->delta < 0 && it->entity == pbody) ++damage_events;
    }
    body = world->profile(pbody);
    if (body && body->status.undead(world->elapsed())) {
      saw_undead = true;
      min_hp_undead = std::min(min_hp_undead, body->health);
    }
  }
  check(saw_undead, "bandage triggered undead");
  check(arcs > 0, "battery discharges during undead body contact");
  check(min_hp_undead >= 1.0, "undead player does not lose hp");
  check(damage_events > 0, "body contact still resolves damage during undead");
}

void scorpion_missile_reports_killer() {
  auto world = make_world();
  const auto body_id = player(*world).body;
  const auto life = player(*world).life;
  const auto pos = world->bodies().find(body_id)->position;
  auto* body = world->profile(body_id);
  body->status.invulnerable_until = 0;
  body->health = 10;
  const auto scorpion = world->spawn_mob_from_catalog(w::Mob::scorpion, w::Rarity::common, pos + core::Vec2{2000, 0});
  check(scorpion.valid(), "scorpion spawned");
  const auto missile = world->spawn_entity(w::EntityKind::projectile, "scorpion missile", pos, 15, 1);
  auto* p = world->profile(missile);
  p->petal = w::Petal::missile;
  p->hostile = true;
  p->damage = 100;
  p->projectile_source = scorpion;
  p->lifetime = world->elapsed() + 5;
  world->step(.05);
  const auto* rec = world->players().find_account(core::AccountId(1));
  const auto* prof = world->profile(body_id);
  check(rec && rec->phase == sim::PlayerPhase::dead, "player died to scorpion missile");
  check(prof && prof->killer_mob && prof->killer_mob->first == w::Mob::scorpion, "scorpion credited as killer");
  (void)life;
}

void mecha_missile_homing_and_termite_filter() {
  struct Launch { core::Vec2 aim{1, 0}; core::Vec2 position{}; };
  auto launch_info = [](w::Petal petal_kind) {
    Launch info;
    w::Loadout loadout{};
    loadout[0] = {petal_kind, w::Rarity::rare};
    loadout[1] = {w::Petal::mecha_antennae, w::Rarity::rare};
    auto world = make_world(loadout);
    steps(*world, 12);
    const auto missile = slot(*world, 0).entity;
    check(missile.valid(), "missile petal materialized");
    info.position = world->bodies().find(missile)->position;
    attack_once(*world);
    world->step(.05);
    const auto* value = world->profile(missile);
    check(value, "missile profile exists");
    const double length = value->projectile_heading.length();
    info.aim = length > 1e-9 ? value->projectile_heading * (1.0 / length) : core::Vec2{1, 0};
    return info;
  };
  auto run = [](const char* label, w::Petal petal_kind, double angle, double distance, w::Mob target_kind, const Launch& info) {
    w::Loadout loadout{};
    loadout[0] = {petal_kind, w::Rarity::rare};
    loadout[1] = {w::Petal::mecha_antennae, w::Rarity::rare};
    auto world = make_world(loadout);
    steps(*world, 12);
    const auto missile = slot(*world, 0).entity;
    const auto& aim = info.aim;
    const auto launch_pos = info.position;
    const core::Vec2 dir{aim.x * std::cos(angle) - aim.y * std::sin(angle),
                         aim.x * std::sin(angle) + aim.y * std::cos(angle)};
    const auto target_pos = launch_pos + dir * distance;
    core::EntityId target;
    if (target_kind == w::Mob::rock) {
      target = world->spawn_mob(w::Mob::rock, target_pos, 5, 1e6);
      world->profile(target)->damage = 0;
      world->profile(target)->armor = 0;
    } else {
      target = world->spawn_mob_from_catalog(target_kind, w::Rarity::common, target_pos);
      world->profile(target)->damage = 0;
    }
    attack_once(*world);
    world->step(.05);
    double dot_target0 = 0, dot_target_last = 0;
    double dot_aim0 = 0, dot_aim_last = 0;
    bool homing = false;
    double effect_radius = -1;
    for (int tick = 0; tick < 10; ++tick) {
      const auto* value = world->profile(missile);
      if (!value || value->kind != w::EntityKind::projectile) break;
      homing = value->homing;
      effect_radius = value->effect_radius;
      const double speed = value->velocity.length();
      if (speed > 1e-9) {
        const auto vdir = value->velocity * (1.0 / speed);
        if (tick == 0) { dot_aim0 = vdir.dot(aim); dot_target0 = vdir.dot(dir); }
        dot_aim_last = vdir.dot(aim);
        dot_target_last = vdir.dot(dir);
      }
      world->step(.05);
    }
    const auto* launched = world->profile(missile);
    if (target_kind == w::Mob::rock) {
      check(homing && launched, std::string(label) + " missile is homing");
      check(std::abs(effect_radius - 1000.0) < 1e-9, std::string(label) + " homing range 1000, got " + std::to_string(effect_radius));
      check(dot_target_last > dot_target0 + .05, std::string(label) + " turns toward far target");
    } else {
      check(world->profile(target) && world->profile(target)->health == 1, "termite mound remains untouched");
      check(std::abs(dot_target_last - dot_target0) < 1e-6, std::string(label) + " does not lock onto invulnerable termite mound");
      check(dot_aim_last == dot_aim0 || std::abs(dot_aim_last - dot_aim0) < 1e-9, "termite test missile keeps heading");
    }
  };
  const auto mecha = launch_info(w::Petal::mecha_missile);
  run("mecha far 950", w::Petal::mecha_missile, .8, 950, w::Mob::rock, mecha);
  run("mecha termite mound 300", w::Petal::mecha_missile, .4, 300, w::Mob::termite_mound, mecha);
}

void web_flight_stays_in_bounds() {
  for (const auto kind : {w::Petal::web, w::Petal::electric_web}) {
    w::Loadout loadout{};
    loadout[0] = {kind, kind == w::Petal::web ? w::Rarity::unusual : w::Rarity::rare};
    auto world = make_world(loadout, high_health);
    world->bodies().find(player(*world).body)->position = {6370, 6370};
    steps(*world, 60);
    const auto entity = slot(*world, 0).entity;
    std::uint32_t seq = 0;
    bool flying = false, landed = false;
    double radius = 0;
    core::Vec2 last_pos{6370, 6370}, land_pos{};
    for (int tick = 0; tick < 120; ++tick) {
      ++seq;
      world->enqueue_input(core::ConnectionId(1), player(*world).life,
        {seq, static_cast<std::uint8_t>(sim::input_baseline_bit | sim::input_attack_bit), 0, 0, 255, 1});
      world->step(.05);
      const auto* body = world->bodies().find(entity);
      const auto* profile = world->profile(entity);
      if (!body || !profile) {
        if (flying) { landed = true; land_pos = last_pos; }
        break;
      }
      if (!flying && profile->web_flight) { flying = true; radius = profile->radius; }
      if (!flying) continue;
      last_pos = body->position;
      check(last_pos.x - radius >= 0 && last_pos.x + radius <= 6400 &&
            last_pos.y - radius >= 0 && last_pos.y + radius <= 6400, "web flight stays inside map bounds");
      if (!profile->web_flight) { landed = true; land_pos = body->position; break; }
    }
    check(flying && landed, "web launched and landed");
    check(land_pos.x - radius >= 0 && land_pos.x + radius <= 6400 &&
          land_pos.y - radius >= 0 && land_pos.y + radius <= 6400, "web landing stays inside map bounds");
  }
}

void ground_uranium_respects_walls() {
  const char* ring = "[[[2810,2810],[3190,2810],[3190,2910],[2810,2910]],"
      "[[2810,3090],[3190,3090],[3190,3190],[2810,3190]],"
      "[[2810,2810],[2910,2810],[2910,3190],[2810,3190]],"
      "[[3090,2810],[3190,2810],[3190,3190],[3090,3190]]]";
  w::Loadout loadout{};
  loadout[0] = {w::Petal::uranium, w::Rarity::rare};
  auto world = make_world(loadout, high_health, ring);
  steps(*world, 60);
  const auto entity = slot(*world, 0).entity;
  std::uint32_t seq = 0;
  core::Vec2 last_pos{};
  bool moved_to_ground = false;
  for (int tick = 0; tick < 80; ++tick) {
    ++seq;
    world->enqueue_input(core::ConnectionId(1), player(*world).life,
      {seq, static_cast<std::uint8_t>(sim::input_baseline_bit | sim::input_attack_bit), 0, 0, 255, 1});
    world->step(.05);
    const auto* b = world->bodies().find(entity);
    const auto* pr = world->profile(entity);
    if (!b || !pr) break;
    last_pos = b->position;
    if (!pr->orbit) {
      moved_to_ground = true;
      check(last_pos.x > 2910 && last_pos.x < 3090 && last_pos.y > 2910 && last_pos.y < 3090,
            "ground uranium stays inside the walled room");
    }
  }
  check(moved_to_ground, "uranium landed on the ground");
}

void sponge_debt_survives_transfer() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::sponge, w::Rarity::common};
  auto a = make_world(loadout, high_health);
  const auto pbody = player(*a).body;
  steps(*a, 400);
  auto* p = a->profile(pbody);
  p->health = p->max_health;
  p->status.invulnerable_until = 0;
  p->armor = 0;
  const auto rock = a->spawn_mob(w::Mob::rock, center(*a), 20, 1e9);
  auto* m = a->profile(rock);
  m->damage = 500;
  m->armor = 0;
  a->step(.05);
  const auto slot_after_hit = a->petal_slot_status(player(*a).life)[0];
  check(slot_after_hit.counter && *slot_after_hit.counter >= 400, "sponge stored debt");
  a->bodies().find(rock)->position = center(*a) + core::Vec2{1500, 0};
  a->step(.05);
  const auto hp_next = a->profile(pbody)->health;
  const auto snap = a->transfer_snapshot(core::AccountId(1));
  check(snap.has_value(), "transfer snapshot exists");
  const core::Vec2 landing = center(*a);
  check(a->detach_transfer(core::AccountId(1), player(*a).life), "transfer detached");
  auto b = std::make_unique<w::WorldInstance>(core::WorldInstanceId(302), fixture_map("fixture"), 43, catalog());
  check(b->accept_transfer(*snap, landing), "transfer accepted");
  steps(*b, 20);
  const auto* bp = b->profile(player(*b).body);
  check(bp, "transferred player exists");
  const double hp_at_dest = bp->health;
  steps(*b, 100);
  const auto* bp2 = b->profile(player(*b).body);
  const auto bslot2 = b->petal_slot_status(player(*b).life)[0];
  check(bp2 && hp_at_dest > hp_next - 20 && hp_at_dest < hp_next + 20, "debt continues after arrival");
  check(bslot2.counter && *bslot2.counter == 0, "sponge debt drained at destination");
  (void)bp2;
}

void light_bulb_provokes_mobile_mobs_only() {
  struct Target { w::Mob mob; const char* name; bool expect; };
  const Target targets[] = {{w::Mob::shell, "shell", true}, {w::Mob::ladybug, "ladybug", true},
                            {w::Mob::cactus, "cactus", false}, {w::Mob::rock, "rock", false}};
  for (const auto& t : targets) {
    w::Loadout loadout{};
    loadout[0] = {w::Petal::bulb, w::Rarity::common};
    auto world = make_world(loadout);
    steps(*world, 12);
    const auto base = center(*world);
    const auto id = world->spawn_mob_from_catalog(t.mob, w::Rarity::common, base + core::Vec2{200, 0});
    check(id.valid(), std::string(t.name) + " spawned");
    world->profile(id)->damage = 0;
    const auto cursor = world->event_cursor();
    steps(*world, 40);
    bool provoked = false;
    for (auto it = world->events_after(cursor); it != world->events().end(); ++it)
      if (it->get<w::event::Provoked>() && it->entity == id) { provoked = true; break; }
    check(provoked == t.expect, std::string("light bulb provoke ") + t.name + " expected " + (t.expect ? "1" : "0"));
  }
}

void desert_centipede_burrows_while_chasing() {
  auto world = make_world({}, high_health);
  const auto pbody = player(*world).body;
  auto* p = world->profile(pbody);
  p->health = p->max_health;
  p->status.invulnerable_until = 0;
  const auto head = world->spawn_mob_from_catalog(w::Mob::centipede_desert, w::Rarity::epic, center(*world) + core::Vec2{400, 0});
  check(world->profile(head), "desert centipede spawned");
  auto* hp = world->profile(head);
  hp->armor = 0;
  hp->damage = 0;
  hp->health = hp->max_health = 1e9;
  const auto shot = world->spawn_entity(w::EntityKind::projectile, "fixture impact",
      world->bodies().find(head)->position, .1, 1, player(*world).account, player(*world).life);
  auto* sv = world->profile(shot);
  sv->petal = w::Petal::peas;
  sv->damage = 1;
  sv->lifetime = world->elapsed() + 1;
  int buried_ticks = 0;
  for (int tick = 0; tick < 240; ++tick) {
    if (auto* pb = world->profile(pbody)) pb->health = std::max(pb->health, pb->max_health * .9);
    world->step(.05);
    if (!world->profile(head) || !world->bodies().find(head)) break;
    if (world->view(head)->effect_flags & 8) ++buried_ticks;
  }
  check(world->profile(head), "desert centipede survives the chase");
  check(buried_ticks > 0, "desert centipede burrows while provoked");
}

void damaged_mob_flees_without_target() {
  w::Loadout loadout{};
  loadout[0] = {w::Petal::uranium, w::Rarity::rare};
  auto world = make_world(loadout, high_health);
  steps(*world, 30);
  attack_once(*world);
  steps(*world, 15);
  auto* p = world->profile(player(*world).body);
  p->health = p->max_health;
  p->status.burrow_until = world->elapsed() + 100;
  const auto ladybug = world->spawn_mob_from_catalog(w::Mob::ladybug, w::Rarity::common, center(*world) + core::Vec2{300, 0});
  auto* mob = world->profile(ladybug);
  mob->damage = 0; mob->armor = 0; mob->health = mob->max_health = 1e9;
  const auto start_pos = world->bodies().find(ladybug)->position;
  int provoked = 0;
  for (int tick = 0; tick < 60; ++tick) {
    const auto cursor = world->event_cursor();
    world->step(.05);
    for (auto it = world->events_after(cursor); it != world->events().end(); ++it)
      if (const auto* prov = it->get<w::event::Provoked>(); prov && it->entity == ladybug) ++provoked;
  }
  const auto end_pos = world->bodies().find(ladybug)->position;
  check(provoked == 0, "burrowed player holds no aggro");
  check(end_pos.x > start_pos.x + 1, "damaged mob without target flees from the hit");
  (void)mob;
}
}  // namespace

int main() {
  w::WorldInstance::enable_event_diagnostics();
  try {
    pincer_rarity_scaling();
    heavy_rotation_slowdown();
    web_does_not_slow_shell();
    sponge_ignores_relic_shared_damage();
    salt_reflect_keeps_damage_kind();
    shovel_blocks_only_surface_worm_damage();
    mjolnir_does_not_damage_projectiles();
    magic_leaf_regens_mana_while_burrowed();
    bandage_allows_body_contact_effects();
    scorpion_missile_reports_killer();
    mecha_missile_homing_and_termite_filter();
    web_flight_stays_in_bounds();
    ground_uranium_respects_walls();
    sponge_debt_survives_transfer();
    light_bulb_provokes_mobile_mobs_only();
    desert_centipede_burrows_while_chasing();
    damaged_mob_flees_without_target();
    std::cout << "main_mode_audit_test: passed\n";
  } catch (const std::exception& error) {
    std::cerr << "main_mode_audit_test failed: " << error.what() << "\n";
    return 1;
  }
  return 0;
}