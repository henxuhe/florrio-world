#pragma once

#include "world/interactions.hpp"
#include "world/world_instance.hpp"

#include <limits>

namespace florr::world {

// Per-step query and scratch buffers shared by targeting, movement and spawning.
struct WorldInstance::MobTargets {
  explicit MobTargets(WorldInstance& instance)
      : world(instance), targets(instance), interactions(instance) {}
  const WorldInstance& world;
  EntityQuery targets;
  InteractionRules interactions;
  std::vector<std::size_t> nearby_targets;
  // Player bodies and profiles survive the AI pass. Keep account order for
  // equal-distance targets and read live health/status when testing a lock.
  struct PlayerTarget {
    const sim::Body* body;
    const EntityProfile* profile;
    double visibility;
  };
  std::vector<PlayerTarget> player_targets;
  double indexed_visibility{};
  struct LodView {
    core::Aabb full_rate;
    core::Aabb half_rate;
  };
  std::vector<LodView> lod_views;
  std::optional<core::SnapshotGrid> lod_grid;
  [[nodiscard]] bool lod_due(core::Vec2 position, std::uint32_t slot, std::uint64_t tick) const;
  struct PlayerMatch {
    const PlayerTarget* player{};
    double distance{std::numeric_limits<double>::infinity()};
  };
  struct Sample {
    core::Vec2 position;
    std::uint32_t generation{};
    bool due{};
    bool searched{};
    PlayerMatch match;
  };
  std::vector<Sample> samples;
  [[nodiscard]] const Sample* sample(const sim::Body& body) const {
    if (body.id.slot >= samples.size()) return nullptr;
    const auto& value = samples[body.id.slot];
    return value.generation == body.id.generation && value.position == body.position ? &value
                                                                                     : nullptr;
  }
  void prepare_sight(const TickTasks& tasks);
  [[nodiscard]] bool visible(const sim::Body& body, const EntityProfile& mob, bool friendly,
                             const sim::Body& other, const EntityProfile& candidate) const;
  [[nodiscard]] PlayerMatch nearest_player(const sim::Body& body, const EntityProfile& mob,
                                           double radius, double padding) const;
  std::vector<core::EntityId> summoned_targets;
  std::vector<std::uint32_t> summon_generations;
  std::vector<std::uint32_t> wild_mob_generations;
  std::vector<std::uint32_t> summon_team_ids;
  std::map<core::AccountId, std::uint32_t> account_team_ids;
  std::vector<std::uint32_t> non_mecha_generations;
  std::vector<core::EntityId> honey_targets;
  bool has_corrupted_player{};
  bool wild_mob_grid_ready{};
  bool summon_grid_ready{};
};

}  // namespace florr::world
