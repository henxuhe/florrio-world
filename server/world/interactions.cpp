#include "world/interactions.hpp"

#include "world/world_instance.hpp"

#include <algorithm>

namespace florr::world {

InteractionRules::InteractionRules(const WorldInstance& world)
    : world_(world), pvp_(world.map().map_id() == "hel" || world.catalog()->rift_mode()),
      team_healing_(!pvp_ && world.map().map_id() != "rift") {
  if (!pvp_ && (world_.tick_tuning_.ultra_corruption_pvp_enabled ||
                world_.tick_tuning_.super_corruption_pvp_enabled)) {
    for (const auto& [account, player] : world_.players_.present()) {
      (void)account;
      if (player.phase == sim::PlayerPhase::alive &&
          world_.has_direct_pvp_corruption(player.life)) {
        direct_pvp_active_ = true;
        break;
      }
    }
  }
}

InteractionRules::Relation InteractionRules::relation(core::AccountId first,
                                                      core::AccountId second) const {
  if (!first.valid() || !second.valid()) {
    return Relation::unowned;
  }
  if (world_.owner_account(first) == world_.owner_account(second)) {
    return Relation::same_owner;
  }
  return pvp_ ? Relation::enemy : Relation::ally;
}

bool InteractionRules::squadmates(core::AccountId first, core::AccountId second) {
  if (!world_.squad_handler_) {
    return false;
  }
  const auto first_owner = world_.owner_account(first);
  const auto second_owner = world_.owner_account(second);
  auto [entry, inserted] = squads_.try_emplace(first_owner);
  if (inserted) {
    entry->second = world_.squad_for(first_owner);
  }
  return std::ranges::find(entry->second, second_owner) != entry->second.end();
}

bool InteractionRules::corrupted(core::LifeId life) const {
  const auto* player = world_.players_.find_life(life);
  const auto* flower = player ? world_.profile(player->body) : nullptr;
  if (player && player->phase == sim::PlayerPhase::dead) {
    return flower && (flower->death_appearance_flags & 512u);
  }
  if (flower && flower->status.corrupted_until > world_.elapsed_) return true;
  // Equipped Corruption applies even if the slot or ordinary abilities are disabled.
  return std::ranges::any_of(world_.petal_indices(life), [&](auto index) {
    return world_.petal_slots_[index].kind == Petal::corruption;
  });
}

bool InteractionRules::status_corrupted(core::LifeId life) const {
  if (!life.valid()) return false;
  const auto* player = world_.players_.find_life(life);
  const auto* flower = player ? world_.profile(player->body) : nullptr;
  return flower && flower->status.corrupted_until > world_.elapsed_;
}

bool InteractionRules::status_corrupted_account(core::AccountId account) const {
  if (!account.valid()) return false;
  const auto* player = world_.players_.find_account(account);
  const auto* flower = player && player->phase == sim::PlayerPhase::alive
                           ? world_.profile(player->body)
                           : nullptr;
  return flower && flower->status.corrupted_until > world_.elapsed_;
}

bool InteractionRules::unique_corruption_account(core::AccountId account) const {
  if (!account.valid()) return false;
  const auto* player = world_.players_.find_account(account);
  return player && player->phase == sim::PlayerPhase::alive &&
         world_.has_unique_corruption(player->life);
}

bool InteractionRules::direct_pvp_corrupted_account(core::AccountId account) const {
  if (!direct_pvp_active_ || !account.valid()) return false;
  const auto* player = world_.players_.find_account(account);
  return player && player->phase == sim::PlayerPhase::alive &&
         world_.has_direct_pvp_corruption(player->life);
}

bool InteractionRules::eligible_direct_pvp_victim(core::AccountId account) const {
  if (!account.valid()) return false;
  const auto* player = world_.players_.find_account(account);
  if (!player || player->phase != sim::PlayerPhase::alive) return false;
  const auto* body = world_.bodies().find(player->body);
  if (!body || !body->alive || world_.map().petals_disabled(body->position)) return false;
  return world_.player_level(account) >= world_.tick_tuning_.corruption_pvp_min_level;
}

bool InteractionRules::pvp_corrupted_account(core::AccountId account) const {
  const auto& players = world_.players_.present();
  const auto it = players.find(account);
  if (it == players.end() || it->second.phase != sim::PlayerPhase::alive) return false;
  const auto* flower = world_.profile(it->second.body);
  return (flower && flower->status.corrupted_until > world_.elapsed_) ||
         world_.has_unique_corruption(it->second.life);
}

bool InteractionRules::are_pvp_opponents(core::AccountId first, core::AccountId second) const {
  if (!first.valid() || !second.valid() ||
      world_.owner_account(first) == world_.owner_account(second)) {
    return false;
  }
  if (pvp_) {
    return relation(first, second) == Relation::enemy;
  }
  if (pvp_corrupted_account(first) && pvp_corrupted_account(second)) {
    return true;
  }
  if (direct_pvp_active_) {
    if (direct_pvp_corrupted_account(first) && eligible_direct_pvp_victim(second)) {
      return true;
    }
    if (direct_pvp_corrupted_account(second) && eligible_direct_pvp_victim(first)) {
      return true;
    }
  }
  return false;
}

bool InteractionRules::shares_damage(const EntityProfile& a, const EntityProfile& b) {
  switch (relation(a.owner, b.owner)) {
    case Relation::unowned:
      return !a.owner.valid() && !b.owner.valid();
    case Relation::same_owner:
      return true;
    case Relation::enemy:
      return false;
    case Relation::ally:
      if (are_pvp_opponents(a.owner, b.owner)) {
        return false;
      }
      return (team_healing_ && !corrupted(a.owner_life) && !corrupted(b.owner_life)) ||
             squadmates(a.owner, b.owner);
  }
  return false;
}

bool InteractionRules::player_side_target(const EntityProfile& target) {
  switch (target.kind) {
    case EntityKind::player:
      return true;
    case EntityKind::mob:
    case EntityKind::projectile:
      return is_friendly_body(target);
    case EntityKind::petal:
      return !target.hostile && target.health > 0 &&
             (target.orbit || target.web_flight || target.petal == Petal::wax ||
              target.petal == Petal::moon);
    case EntityKind::drop:
    case EntityKind::npc:
      return false;
  }
  return false;
}

bool InteractionRules::pvp_candidate(const EntityProfile& target) const {
  // Teleport markers, Broccoli pellets and ground webs are not PvP targets.
  return target.owner.valid() &&
         (pvp_ || pvp_corrupted_account(target.owner) ||
          (direct_pvp_active_ && eligible_direct_pvp_victim(target.owner))) &&
         target.native_projectile_type != 10 &&
         target.native_projectile_type != 13 && !target.native_web && player_side_target(target);
}

bool InteractionRules::pvp_target(core::AccountId owner, const EntityProfile& target) const {
  if (!owner.valid() || !target.owner.valid() ||
      target.native_projectile_type == 10 || target.native_projectile_type == 13 ||
      target.native_web || !player_side_target(target)) {
    return false;
  }
  return are_pvp_opponents(owner, target.owner);
}

bool InteractionRules::can_target(AttackSource source, const EntityProfile& target,
                                  Attack attack) const {
  const bool wild = source.side == AttackSource::Side::wild;
  if (source.side == AttackSource::Side::player) {
    const EntityProfile* ghost = nullptr;
    if (target.kind == EntityKind::mob && target.invisible) {
      ghost = &target;
    } else if (target.hostile && target.projectile_source.valid()) {
      if (const auto* parent = world_.profile(target.projectile_source);
          parent && parent->kind == EntityKind::mob && parent->invisible) {
        ghost = parent;
      }
    }
    if (ghost && !world_.can_see_ghost(source.owner, *ghost)) {
      return false;
    }
  }
  switch (attack) {
    // These two mob abilities use PvE sides even in Hel. The aura reaches
    // owned bodies that do not have an ordinary attackable hitbox.
    case Attack::mob_laser:
      return target.kind != EntityKind::petal &&
             (wild ? (player_side_target(target) || target.mob == Mob::gambler)
                   : is_hostile_mob_body(target));
    case Attack::mob_aura:
      return target.kind != EntityKind::drop &&
             (wild ? (is_friendly_body(target) || target.mob == Mob::gambler)
                   : is_hostile_mob_body(target));
    case Attack::attraction:
      if (target.health <= 0 || target.mob == Mob::assembler || target.mob == Mob::termite_mound ||
          target.mob == Mob::fire_ant_burrow) {
        return false;
      }
      [[fallthrough]];
    case Attack::ground:
      if (target.kind != EntityKind::player && target.kind != EntityKind::mob &&
          !(target.kind == EntityKind::petal &&
            (target.petal == Petal::moon || target.petal == Petal::wax))) {
        return false;
      }
      break;
    case Attack::chain:
      if (target.native_projectile_type && (wild ? target.owner.valid() : target.hostile)) {
        return true;
      }
      [[fallthrough]];
    case Attack::area:
      if (!wild && target.kind == EntityKind::projectile && target.hostile) {
        return true;
      }
      break;
    case Attack::direct:
      break;
  }
  if (wild) {
    return player_side_target(target) || target.mob == Mob::gambler;
  }
  return is_hostile_mob_body(target) ||
         (source.side == AttackSource::Side::any_player ? pvp_candidate(target)
                                                        : pvp_target(source.owner, target));
}

bool InteractionRules::radiation_target(std::optional<core::LifeId> life,
                                        const EntityProfile& target) {
  // Radiation includes its own flower and unowned mobs, independent of PvP.
  return (target.kind == EntityKind::player && (!life || target.owner_life == *life)) ||
         (target.kind == EntityKind::mob && !target.owner.valid());
}

bool InteractionRules::uses_summon_ai(const EntityProfile& mob, const MobBehavior& behavior) {
  if (mob.corrupted_digger) {
    return false;
  }
  return mob.owner.valid() || behavior.aggro == MobAggro::ally;
}

bool InteractionRules::summon_target(const EntityProfile& source, const EntityProfile& target) {
  if (target.kind == EntityKind::player) {
    return pvp_target(source.owner, target);
  }
  if (target.kind != EntityKind::mob || target.mob == Mob::termite_mound ||
      target.mob == Mob::assembler) {
    return false;
  }
  if (target.invisible && !world_.can_see_ghost(source.owner, target)) {
    return false;
  }
  if (target.corrupted_digger) {
    return true;
  }
  if (target.owner.valid()) {
    switch (relation(source.owner, target.owner)) {
      case Relation::unowned:
      case Relation::same_owner:
        return false;
      case Relation::enemy:
        return true;
      case Relation::ally:
        if (are_pvp_opponents(source.owner, target.owner)) {
          return true;
        }
        return !squadmates(source.owner, target.owner);
    }
  }
  if (target.mob == Mob::none) {
    return true;
  }
  const auto aggro = world_.behavior(target.mob).aggro;
  return aggro != MobAggro::ally && aggro != MobAggro::npc;
}

bool InteractionRules::combat_mob(const EntityProfile& target) const {
  if (target.kind != EntityKind::mob || target.map_object != MapObjectKind::none) {
    return false;
  }
  const auto aggro = world_.behavior(target.mob).aggro;
  return aggro != MobAggro::npc && aggro != MobAggro::object;
}

bool InteractionRules::wild_target(Mob attacker, const EntityProfile& target) const {
  if (target.kind == EntityKind::player) {
    return true;
  }
  if (target.kind != EntityKind::mob) {
    return false;
  }
  if (attacker == Mob::mecha_flower && is_mecha_mob(target.mob)) {
    return false;
  }
  return is_friendly_body(target) || target.mob == Mob::gambler ||
         ((attacker == Mob::gambler || attacker == Mob::mecha_flower ||
           attacker == Mob::digger) &&
          combat_mob(target));
}

}  // namespace florr::world
