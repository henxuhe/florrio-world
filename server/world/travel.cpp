#include "world/world_instance.hpp"

#include "core/id.hpp"
#include "world/combat_math.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace florr::world {

std::optional<core::Vec2> WorldInstance::safe_near(core::Vec2 center, double radius,
                                                   const MapShape* region,
                                                   core::EntityId ignore) const {
  if (!center.finite() || !(radius >= 0)) {
    return {};
  }
  // A Pyramid reset relocates survivors before the new map's tree is ready.
  const auto* blockers = entity_query_index_ready_ ? &entity_query_index_ : nullptr;
  for (unsigned sample = 0; sample < 129; ++sample) {
    const double angle = static_cast<double>(sample % 16) * tau / 16;
    const double distance = sample == 0 ? 0 : radius * std::ceil(sample / 16.0) / 8;
    const auto point = center + core::Vec2{std::cos(angle), std::sin(angle)} * distance;
    if ((region && !region->contains(point, 0)) || map_->blocked(point, player_radius)) {
      continue;
    }
    if (position_available(point, player_radius, ignore, blockers)) {
      return point;
    }
  }
  return {};
}

const CheckpointProgress* WorldInstance::checkpoint_progress(core::AccountId account) const {
  const auto found = checkpoints_.find(account);
  return found == checkpoints_.end() ? nullptr : &found->second;
}

void WorldInstance::restore_checkpoint(core::AccountId account,
                                       const CheckpointProgress& progress) {
  if (!account.valid() || progress.map_id.empty() ||
      progress.map_id.size() > core::map_id_bytes ||
      progress.checkpoint_id.empty() ||
      progress.checkpoint_id.size() > core::checkpoint_id_bytes || progress.tier < 0) {
    throw std::invalid_argument("Invalid checkpoint progress");
  }
  checkpoints_[account] = progress;
}

void WorldInstance::set_reentry_point(core::AccountId account, std::optional<core::Vec2> position) {
  if (position) {
    if (!account.valid() || !position->finite()) {
      throw std::invalid_argument("Invalid reentry point");
    }
    reentry_points_[account] = *position;
  } else {
    reentry_points_.erase(account);
  }
}

void WorldInstance::set_restart_spawn_point(core::AccountId account,
                                            std::optional<core::Vec2> position) {
  if (position) {
    if (!account.valid() || !position->finite()) {
      throw std::invalid_argument("Invalid restart spawn point");
    }
    restart_spawn_points_[account] = *position;
  } else {
    restart_spawn_points_.erase(account);
  }
}

void WorldInstance::queue_checkpoint_commit(PendingCheckpoint entry) {
  for (auto& existing : pending_checkpoints_) {
    if (existing.owner != entry.owner) continue;
    if (!entry.from_touch) {
      existing.progress.death_count = entry.progress.death_count;
      return;
    }
    existing = std::move(entry);
    return;
  }
  pending_checkpoints_.push_back(std::move(entry));
}

void WorldInstance::commit_checkpoints() {
  if (pending_checkpoints_.empty()) return;
  auto batch = std::move(pending_checkpoints_);
  pending_checkpoints_.clear();
  for (auto& item : batch) {
    bool committed = true;
    try {
      if (checkpoint_handler_) {
        committed = checkpoint_handler_(item.owner, item.progress);
      }
    } catch (const std::exception&) {
      committed = false;
    }
    if (!committed) {
      if (item.from_touch) {
        record(event::CheckpointPending{item.progress.tier, item.progress.checkpoint_id},
               item.body, item.life, item.position);
      }
      continue;
    }
    checkpoints_[item.owner] = item.progress;
    if (item.from_touch) {
      record(event::Checkpoint{item.progress.tier, item.progress.checkpoint_id},
             item.body, item.life, item.position);
    }
  }
}

void WorldInstance::update_checkpoints() {
  if (map_->checkpoints().empty()) return;
  struct Candidate {
    const MapCheckpoint* checkpoint{};
    core::EntityId body;
    core::LifeId life;
    core::Vec2 position;
    bool is_primary{};
  };
  struct OwnerTouch {
    bool keeping_current{};
    std::optional<Candidate> best;
  };
  std::map<core::AccountId, OwnerTouch> touches;
  for (const auto& [account, player] : players_.present()) {
    const auto* body = store_.find(player.body);
    if (player.phase != sim::PlayerPhase::alive || !body || !body->alive) {
      continue;
    }
    const auto checkpoint_owner = owner_account(account);
    const auto* previous = checkpoint_progress(checkpoint_owner);
    const bool same_map = previous && previous->map_id == map_->map_id();
    const bool is_primary = account == checkpoint_owner;
    for (const auto& checkpoint : map_->checkpoints()) {
      if (!checkpoint.contains(body->position)) {
        continue;
      }
      auto& touch = touches[checkpoint_owner];
      if (same_map && previous->checkpoint_id == checkpoint.id) {
        touch.keeping_current = true;
        continue;
      }
      if (same_map && previous->tier > checkpoint.level) {
        continue;
      }
      if (!touch.best || checkpoint.level > touch.best->checkpoint->level ||
          (checkpoint.level == touch.best->checkpoint->level && is_primary &&
           !touch.best->is_primary)) {
        touch.best = Candidate{&checkpoint, player.body, player.life, body->position, is_primary};
      }
    }
  }
  for (const auto& [checkpoint_owner, touch] : touches) {
    if (!touch.best) continue;
    const auto* previous = checkpoint_progress(checkpoint_owner);
    const bool same_map = previous && previous->map_id == map_->map_id();
    // Prevent same-tier checkpoint ping-pong when two split flowers stand in
    // different equal-tier checkpoints or one flower sits in overlapping bounds.
    if (touch.keeping_current && same_map && touch.best->checkpoint->level <= previous->tier) {
      continue;
    }
    const auto& cp = *touch.best->checkpoint;
    CheckpointProgress next{map_->map_id(),
                            cp.id,
                            cp.level,
                            tick_,
                            previous ? previous->death_count : 0,
                            true};
    if (!checkpoint_handler_) {
      checkpoints_[checkpoint_owner] = next;
      record(event::Checkpoint{cp.level, cp.id}, touch.best->body, touch.best->life,
             touch.best->position);
      continue;
    }
    queue_checkpoint_commit(
        {checkpoint_owner, std::move(next), touch.best->body, touch.best->life,
         touch.best->position, true});
  }
}

std::optional<TransferPlayer> WorldInstance::transfer_snapshot(core::AccountId account) const {
  return transfer_snapshot_impl(account, {}, TransferSnapshotMode::alive);
}

std::optional<TransferPlayer> WorldInstance::mark_transfer_snapshot(
    core::AccountId account, core::LifeId expected_life) const {
  return transfer_snapshot_impl(account, expected_life, TransferSnapshotMode::marked);
}

std::optional<TransferPlayer> WorldInstance::dead_transfer_snapshot(
    core::AccountId account, core::LifeId expected_life) const {
  return transfer_snapshot_impl(account, expected_life, TransferSnapshotMode::dead);
}

std::optional<TransferPlayer> WorldInstance::transfer_snapshot_impl(
    core::AccountId account, core::LifeId expected_life, TransferSnapshotMode mode) const {
  const auto* player = players_.find_account(account);
  const auto* body = player ? store_.find(player->body) : nullptr;
  const auto* value = body ? profile(body->id) : nullptr;
  if (!player || !player->controller.valid() || !body || !value) {
    return {};
  }
  if (mode == TransferSnapshotMode::marked) {
    if (player->life != expected_life || player->phase != sim::PlayerPhase::dead ||
        !marked_lives_.contains(expected_life) || catalog_->rift_mode() ||
        map_->map_id() == "rift") {
      return {};
    }
  } else if (mode == TransferSnapshotMode::dead) {
    if (player->life != expected_life || player->phase != sim::PlayerPhase::dead) {
      return {};
    }
  } else {
    if (player->phase != sim::PlayerPhase::alive || !body->alive || !(value->health > 0)) {
      return {};
    }
  }
  TransferPlayer result;
  result.account = account;
  result.connection = player->controller;
  result.life = player->life;
  result.position = body->position;
  result.dead = mode == TransferSnapshotMode::dead;
  result.health = mode == TransferSnapshotMode::marked ? value->max_health
                  : result.dead                        ? 0.0
                                                       : value->health;
  result.max_health = value->max_health;
  result.name = value->name;
  result.loadout = initial_loadout(account);
  result.talents = player_talents(account);
  result.level = player_level(account);
  result.rift_slots = talent_stats(account).slots;
  // A completed Mark starts a fresh life. Do not transport poison, Undead,
  // unrevivable timers, mana or Second Chance state from the corpse.
  if (mode == TransferSnapshotMode::marked) {
    return result;
  }
  result.hel_score_instance = id_;
  result.hel_score = value->hel_score;
  if (const auto mana = mana_.find(player->life); mana != mana_.end()) {
    result.mana = mana->second;
  }
  for (const auto index : petal_indices(player->life)) {
    const auto& slot = petal_slots_[index];
    if (slot.kind != Petal::sponge) continue;
    if (const auto* petal = profile(slot.entity)) {
      result.sponge_damage.insert(result.sponge_damage.end(),
                                  petal->sponge_damage.begin(), petal->sponge_damage.end());
    }
  }
  if (const auto ready = second_chance_ready_.find(account); ready != second_chance_ready_.end()) {
    result.second_chance_remaining = std::max(0.0, ready->second - elapsed_);
  }
  result.undead_remaining = result.dead ? 0.0 : std::max(0.0, value->status.undead_until - elapsed_);
  result.undead_duration = value->status.undead_duration;
  result.undead_unrevivable = value->status.undead_unrevivable;
  result.undead_slot = value->status.undead_slot;
  if (result.dead) {
    result.death_appearance_flags = value->death_appearance_flags;
    result.killer_mob = value->killer_mob;
    result.poison_death = value->poison_death;
  }
  if (const auto until = unrevivable_until_.find(account); until != unrevivable_until_.end()) {
    result.unrevivable_remaining = std::max(0.0, until->second - elapsed_);
  }
  if (const auto duration = unrevivable_duration_.find(account);
      duration != unrevivable_duration_.end()) {
    result.unrevivable_duration = duration->second;
  }
  if (const auto* progress = checkpoint_progress(account)) {
    result.checkpoint = *progress;
  }
  return result;
}

bool WorldInstance::can_receive_transfer(core::AccountId account, core::Vec2 position,
                                         bool allow_overlap) const {
  const auto* blockers = entity_query_index_ready_ ? &entity_query_index_ : nullptr;
  const bool space_ok = allow_overlap
                            ? (position.finite() && !map_->blocked(position, player_radius))
                            : position_available(position, player_radius, {}, blockers);
  if (!account.valid() || !space_ok ||
      store_.size() + active_loadout_slots + 1 >= maximum_entities) {
    return false;
  }
  if (const auto* player = players_.find_account(account);
      player && player->phase != sim::PlayerPhase::departed) {
    return false;
  }
  return true;
}

std::optional<core::Vec2> WorldInstance::available_transfer_point(core::AccountId account,
                                                                 core::Vec2 position,
                                                                 bool allow_overlap) {
  if (allow_overlap) {
    if (can_receive_transfer(account, position, true)) return position;
    const core::QuadTree terrain_only(map_->bounds());
    const auto point = free_near(position, player_radius, {}, &terrain_only);
    return point && can_receive_transfer(account, *point, true) ? point : std::nullopt;
  }
  // All landing rings run on the router thread before requests can resume.
  // Rebuild once if needed instead of scanning the entire world at each probe.
  const auto point = free_near(position, player_radius, {}, &live_index());
  return point && can_receive_transfer(account, *point, false) ? point : std::nullopt;
}

std::optional<core::Vec2> WorldInstance::available_mark_spawn(core::AccountId account) {
  if ((map_->map_id() != "hel" && !catalog_->rift_mode()) || !account.valid() ||
      store_.size() + active_loadout_slots + 1 >= maximum_entities) {
    return {};
  }
  const auto* player = players_.find_account(account);
  if (player && player->phase != sim::PlayerPhase::departed &&
      player->phase != sim::PlayerPhase::dead) {
    return {};
  }
  const auto ignore = player ? player->body : core::EntityId{};
  const auto& bounds = map_->bounds();
  if (bounds.max_x - bounds.min_x <= player_radius * 2 ||
      bounds.max_y - bounds.min_y <= player_radius * 2) {
    return {};
  }
  // Rejection sampling respects map geometry; one local broad phase serves
  // every probe on a crowded Hel or Rift map.
  EntityQuery targets(*this);
  const auto& blockers = targets.index();
  const auto available = [&](core::Vec2 point) {
    return !map_->blocked(point, player_radius) &&
           position_available(point, player_radius, ignore, &blockers);
  };
  for (unsigned sample = 0; sample < 256; ++sample) {
    const core::Vec2 point{
        std::lerp(bounds.min_x + player_radius, bounds.max_x - player_radius,
                  rng_.unit(core::RngStream::effects)),
        std::lerp(bounds.min_y + player_radius, bounds.max_y - player_radius,
                  rng_.unit(core::RngStream::effects))};
    if (available(point)) return point;
  }
  for (const auto& area : map_->respawn_areas()) {
    if (available(area.center)) return area.center;
  }
  if (available(map_->spawn_point())) return map_->spawn_point();
  return {};
}

bool WorldInstance::detach_transfer(core::AccountId account, core::LifeId expected_life) {
  return detach_transfer_impl(account, expected_life, TransferSnapshotMode::alive);
}

bool WorldInstance::detach_mark_transfer(core::AccountId account, core::LifeId expected_life) {
  return detach_transfer_impl(account, expected_life, TransferSnapshotMode::marked);
}

bool WorldInstance::detach_dead_transfer(core::AccountId account, core::LifeId expected_life) {
  return detach_transfer_impl(account, expected_life, TransferSnapshotMode::dead);
}

bool WorldInstance::detach_transfer_impl(core::AccountId account, core::LifeId expected_life,
                                        TransferSnapshotMode mode) {
  const auto* player = players_.find_account(account);
  if (!player || player->life != expected_life || !player->controller.valid()) {
    return false;
  }
  if (mode == TransferSnapshotMode::marked) {
    if (player->phase != sim::PlayerPhase::dead || !marked_lives_.contains(expected_life)) {
      return false;
    }
  } else if (mode == TransferSnapshotMode::dead) {
    if (player->phase != sim::PlayerPhase::dead) {
      return false;
    }
  } else {
    if (player->phase != sim::PlayerPhase::alive) {
      return false;
    }
  }
  const auto connection = player->controller;
  input_queue_.erase(connection);
  respawn_queue_.erase(connection);
  std::erase_if(rescue_queue_, [&](const auto& request) {
    return request.rescuer_life == expected_life || request.target_life == expected_life;
  });
  const auto result = players_.leave(connection, sim::LeaveKind::transfer);
  if (!result.ok) {
    return false;
  }
  if (split_groups_.contains(account)) {
    clear_split_group(account, false);
  }
  remove_owned_entities(expected_life);
  remove_orphans();
  unrevivable_until_.erase(account);
  unrevivable_duration_.erase(account);
  marked_lives_.erase(expected_life);
  record(event::TransferDetached{}, {}, expected_life, map_->spawn_point());
  interest_index_state_ = InterestIndex::unavailable;
  return true;
}

bool WorldInstance::accept_transfer(const TransferPlayer& incoming, core::Vec2 position,
                                    bool allow_overlap) {
  const auto valid_timer = [](double remaining, double duration) {
    return std::isfinite(remaining) && std::isfinite(duration) && remaining >= 0 &&
           duration >= remaining;
  };
  const bool valid_health = incoming.dead
                                ? (incoming.health == 0 && incoming.max_health > 0)
                                : (incoming.health > 0);
  if (!incoming.connection.valid() || !incoming.life.valid() || !valid_health ||
      !std::isfinite(incoming.health) || !std::isfinite(incoming.max_health) ||
      !std::isfinite(incoming.mana) || incoming.mana < 0 ||
      !valid_timer(incoming.undead_remaining, incoming.undead_duration) ||
      !valid_timer(incoming.unrevivable_remaining, incoming.unrevivable_duration) ||
      !std::isfinite(incoming.undead_unrevivable) || incoming.undead_unrevivable < 0 ||
      (incoming.undead_slot && *incoming.undead_slot >= active_loadout_slots) ||
      std::ranges::any_of(incoming.sponge_damage, [](const SpongeDamage& debt) {
        return !std::isfinite(debt.remaining) || !std::isfinite(debt.per_second) ||
               debt.remaining < 0 || debt.per_second < 0;
      }) ||
      !can_receive_transfer(incoming.account, position, allow_overlap)) {
    return false;
  }
  if (const auto* controlled = players_.find_connection(incoming.connection);
      controlled && controlled->account != incoming.account) {
    return false;
  }
  if (catalog_->rift_mode()) {
    if (incoming.rift_slots < 5 || incoming.rift_slots > active_loadout_slots) return false;
    rift_slots_[incoming.account] = incoming.rift_slots;
  }
  talents_.insert_or_assign(incoming.account, ActiveTalents(incoming.talents));
  levels_[incoming.account] = incoming.level;
  second_chance_ready_[incoming.account] = elapsed_ + incoming.second_chance_remaining;
  start_hel_second_chance_cooldown(incoming.account);
  pending_talents_.erase(incoming.account);
  pending_levels_.erase(incoming.account);
  names_[incoming.account] = incoming.name;
  pending_names_.erase(incoming.account);
  loadouts_[incoming.account] = incoming.loadout;
  pending_loadouts_.erase(incoming.account);
  if (incoming.checkpoint && incoming.checkpoint->map_id == map_->map_id()) {
    const auto* previous = checkpoint_progress(incoming.account);
    if (!previous || previous->map_id != map_->map_id() ||
        incoming.checkpoint->tier >= previous->tier) {
      restore_checkpoint(incoming.account, *incoming.checkpoint);
    }
  }
  const auto result = players_.join(incoming.account, incoming.connection, position);
  if (!result.ok) {
    return false;
  }
  EntityProfile value;
  value.kind = EntityKind::player;
  value.name = incoming.name;
  value.radius = player_radius;
  value.health = incoming.dead ? 0.0 : incoming.health;
  value.max_health = std::max(incoming.health, incoming.max_health);
  value.damage =
      level_base_stats(player_level(incoming.account)).body_damage *
      talent_stats(incoming.account).body_damage;
  value.owner = incoming.account;
  value.owner_life = result.life;
  value.hel_score = incoming.hel_score_instance == id_ || catalog_->rift_mode()
                        ? incoming.hel_score : 0;
  value.status.invulnerable_until =
      incoming.dead ? 0.0 : (elapsed_ + combat_rules_.respawn_protection);
  if (incoming.dead) {
    value.death_appearance_flags = incoming.death_appearance_flags;
    value.killer_mob = incoming.killer_mob;
    value.poison_death = incoming.poison_death;
    value.status.undead_duration = incoming.undead_duration;
  } else if (incoming.undead_remaining > 0) {
    value.status.undead_until = elapsed_ + incoming.undead_remaining;
    value.status.undead_duration = incoming.undead_duration;
    value.status.undead_unrevivable = incoming.undead_unrevivable;
    value.status.undead_slot = incoming.undead_slot;
  }
  if (incoming.unrevivable_remaining > 0) {
    unrevivable_until_[incoming.account] = elapsed_ + incoming.unrevivable_remaining;
    unrevivable_duration_[incoming.account] = incoming.unrevivable_duration;
  } else {
    unrevivable_until_.erase(incoming.account);
    unrevivable_duration_.erase(incoming.account);
  }
  set_profile(result.body, std::move(value));
  if (incoming.dead) {
    if (!players_.kill(result.life).ok) {
      return false;
    }
    refresh_entity_query(result.body);
    mana_[result.life] = 0;
    recompute_player_stats(result.life);
  } else {
    refresh_entity_query(result.body);
    mana_[result.life] = incoming.mana;
    equip_initial_petals(result.life);
    recompute_player_stats(result.life);
    recharge_petals(result.life);
    if (!incoming.sponge_damage.empty()) {
      for (auto& slot : petal_slots_) {
        if (slot.owner_life == result.life && slot.kind == Petal::sponge) {
          slot.pending_sponge_damage = incoming.sponge_damage;
          break;
        }
      }
    }
    mana_[result.life] = std::clamp(mana_[result.life], 0.0, player_stats(result.life).max_mana);
  }
  input_queue_.erase(incoming.connection);
  record(event::TransferAccepted{map_->map_id()}, result.body, result.life, position);
  interest_index_state_ = InterestIndex::unavailable;
  return true;
}

}  // namespace florr::world
