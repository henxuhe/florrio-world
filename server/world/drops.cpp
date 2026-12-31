#include "world/world_instance.hpp"

#include "world/combat_math.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace florr::world {
namespace {

// A defeat can scatter thousands of unrelated stacks in one spatial cell.
// Index by stack identity as well as cell. Bucket collisions only add candidates;
// the exact owner, item and distance checks remain authoritative.
class MergeIndex {
 public:
  MergeIndex(std::span<const DroppedItem> drops, std::vector<std::uint32_t>& heads,
             std::vector<std::uint32_t>& next, double radius = limits::drop_merge_radius)
      : radius_(radius), heads_(heads), next_(next) {
    const auto bucket_count = std::bit_ceil(std::max<std::size_t>(1, drops.size()));
    heads_.assign(bucket_count, end);
    next_.resize(drops.size());
    for (std::uint32_t i = 0; i < drops.size(); ++i) {
      const auto& drop = drops[i];
      if (drop.pickup_attempted) continue;
      auto& head = heads_[bucket(drop, cell(drop.position.x), cell(drop.position.y))];
      next_[i] = head;
      head = i;
    }
  }

  template <typename Visit>
  void nearby(const DroppedItem& drop, Visit visit) const {
    // A diameter-wide search touches at most two cells on either axis.
    const auto x0 = cell(drop.position.x - radius_);
    const auto x1 = cell(drop.position.x + radius_);
    const auto y0 = cell(drop.position.y - radius_);
    const auto y1 = cell(drop.position.y + radius_);
    std::array bins{bucket(drop, x0, y0), bucket(drop, x1, y0),
                    bucket(drop, x0, y1), bucket(drop, x1, y1)};
    std::sort(bins.begin(), bins.end());
    const auto last = std::unique(bins.begin(), bins.end());
    for (auto bin = bins.begin(); bin != last; ++bin) {
      for (auto i = heads_[*bin]; i != end; i = next_[i]) visit(i);
    }
  }

 private:
  static constexpr auto end = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t cell(double position) const {
    // External moves can put a drop outside the map, including negative cells.
    const auto n = std::floor(position / (3 * radius_));
    using Range = std::numeric_limits<std::int32_t>;
    const auto bounded = std::clamp<double>(n, Range::min(), Range::max());
    return static_cast<std::uint32_t>(static_cast<std::int32_t>(bounded));
  }
  std::size_t bucket(const DroppedItem& drop, std::uint32_t x, std::uint32_t y) const {
    const auto owner = drop.owner.value();
    const auto key = owner ^ (owner >> 32) ^ (x * 73856093u) ^ (y * 19349663u) ^
                     (static_cast<unsigned>(drop.kind) * 83492791u) ^
                     (static_cast<unsigned>(drop.rarity) * 2654435761u);
    return key & (heads_.size() - 1);
  }
  double radius_;
  std::vector<std::uint32_t>& heads_;
  std::vector<std::uint32_t>& next_;
};
}  // namespace

std::optional<std::size_t> WorldInstance::find_drop_index(core::EntityId id) const {
  if (id.slot >= drop_index_by_slot_.size()) return std::nullopt;
  const auto index = drop_index_by_slot_[id.slot];
  if (index >= drops_.size() || drops_[index].entity != id) return std::nullopt;
  return static_cast<std::size_t>(index);
}

void WorldInstance::rebuild_drop_index_from(std::size_t start) {
  constexpr auto npos = std::numeric_limits<std::uint32_t>::max();
  for (std::size_t i = start; i < drops_.size(); ++i) {
    const auto slot = drops_[i].entity.slot;
    if (slot >= drop_index_by_slot_.size()) {
      drop_index_by_slot_.resize(slot + 1, npos);
    }
    drop_index_by_slot_[slot] = static_cast<std::uint32_t>(i);
  }
}

void WorldInstance::collect_retryable_rewards(std::set<std::string>& keys) const {
  // Submitted batches stay in the queues until the world consumes their results.
  for (const auto& defeat : pending_mob_defeats_) keys.insert(defeat.key);
  for (const auto& pickup : pending_pickups_) keys.insert(pickup.drop.key);
  // An unconfirmed pickup can also be between attempts, outside the queue.
  for (const auto& drop : drops_) {
    if (drop.pickup_attempted) keys.insert(drop.key);
  }
  for (const auto& [account, player] : players_.present()) {
    if (player.life.valid()) keys.insert(sacrifice_key(player.life));
  }
}

void WorldInstance::finish_rewards() {
  next_defeat_commit_ = 0;
  commit_checkpoints();
  commit_mob_defeats();
  commit_pickups();
}

void WorldInstance::commit_mob_defeats() {
  if ((!mob_defeat_handler_ && !defeat_batch_) || elapsed_ < next_defeat_commit_) {
    return;
  }
  while (!pending_mob_defeats_.empty()) {
    if (defeat_batch_) {
      if (submitted_defeats_.empty()) {
        const auto count =
            std::min<std::size_t>(limits::maximum_reward_batch, pending_mob_defeats_.size());
        const auto end = pending_mob_defeats_.begin() + static_cast<std::ptrdiff_t>(count);
        submitted_defeats_.assign(pending_mob_defeats_.begin(), end);
      }
      const auto committed = defeat_batch_(submitted_defeats_);
      if (!committed) return;
      const auto count = static_cast<std::ptrdiff_t>(submitted_defeats_.size());
      submitted_defeats_.clear();
      if (!*committed) {
        next_defeat_commit_ = elapsed_ + limits::drop_retry_seconds;
        return;
      }
      pending_mob_defeats_.erase(pending_mob_defeats_.begin(), pending_mob_defeats_.begin() + count);
      continue;
    }
    if (!mob_defeat_handler_(pending_mob_defeats_.front())) {
      next_defeat_commit_ = elapsed_ + limits::drop_retry_seconds;
      return;
    }
    pending_mob_defeats_.pop_front();
  }
}

void WorldInstance::erase_drops(std::span<const core::EntityId> entities) {
  if (entities.empty()) return;
  if (entities.size() == 1) {
    erase_entity(entities.front());
    return;
  }
  // Preserve retirement/free-list order, but compact the dense drop array once.
  for (const auto entity : entities) erase_entity_impl(entity, false);
  // A sweep often claims consecutive drops in creation order. Each callback
  // must see the previous batch retired, but need not recheck every survivor.
  const auto first = std::ranges::find(drops_, entities.front(), &DroppedItem::entity);
  if (static_cast<std::size_t>(drops_.end() - first) >= entities.size() &&
      std::equal(entities.begin(), entities.end(), first,
                 [](auto id, const DroppedItem& drop) { return id == drop.entity; })) {
    const auto start_pos = static_cast<std::size_t>(first - drops_.begin());
    drops_.erase(first, first + static_cast<std::ptrdiff_t>(entities.size()));
    rebuild_drop_index_from(start_pos);
    return;
  }
  std::erase_if(drops_, [&](const auto& drop) { return !store_.find(drop.entity); });
  rebuild_drop_index_from(0);
}

void WorldInstance::update_drops(double dt, const TickTasks& tasks) {
  // Garden/Ant-Hell-2: cards share a birth position, then ease into their
  // polygon. Merge searches are delayed so the initial spread remains visible.
  const double fraction = -std::expm1(-9 * dt);
  using Indices = std::vector<std::size_t>;
  const bool merge_allowed = !catalog_->rift_mode();
  const bool crowded = drops_.size() >= limits::drop_compact_threshold;
  const bool large_floor = drops_.size() >= 512;
  const bool merge = merge_allowed && (!large_floor || elapsed_ >= next_drop_merge_sweep_);
  const auto due = tasks.collect<Indices>(drops_.size(), 512, [&](std::size_t i, Indices& ready) {
    auto& drop = drops_[i];
    auto* body = store_.find(drop.entity);
    if (!body) return;
    if (merge && !drop.pickup_attempted && elapsed_ >= drop.next_merge_time) ready.push_back(i);
    if (drop.position == drop.destination && body->position == drop.position) return;
    drop.destination += body->position - drop.position;
    drop.position = body->position;
    const auto movement = (drop.destination - drop.position) * fraction;
    drop.position = map_->resolve_move(drop.position, movement, 35);
    body->position = drop.position;
  });
  const double merge_radius =
      crowded ? limits::drop_wide_merge_radius : limits::drop_merge_radius;
  const double merge_radius_sq = merge_radius * merge_radius;
  if (crowded && elapsed_ >= next_crowded_lifetime_sweep_) {
    next_crowded_lifetime_sweep_ = elapsed_ + 1.0;
    const bool very_crowded = drops_.size() >= limits::maximum_drops / 2;
    const double cap_rare_lifetime = elapsed_ + limits::drop_crowded_low_rarity_lifetime;
    const double cap_epic_lifetime = elapsed_ + 45.0;
    for (const auto& drop : drops_) {
      if (drop.pickup_attempted) continue;
      if (drop.rarity <= Rarity::rare) {
        if (auto* prof = profile(drop.entity);
            prof && !prof->map_pickup && !prof->pickup_reserved &&
            prof->lifetime > cap_rare_lifetime) {
          prof->lifetime = cap_rare_lifetime;
        }
      } else if (very_crowded && drop.rarity == Rarity::epic) {
        if (auto* prof = profile(drop.entity);
            prof && !prof->map_pickup && !prof->pickup_reserved &&
            prof->lifetime > cap_epic_lifetime) {
          prof->lifetime = cap_epic_lifetime;
        }
      }
    }
  }
  if (!merge || std::ranges::all_of(due, [](const auto& block) { return block.empty(); })) return;
  if (large_floor) next_drop_merge_sweep_ = elapsed_ + 0.25;
  constexpr std::size_t max_drop_merges_per_tick = 512;
  std::vector<core::EntityId> merged;
  std::vector<std::uint8_t> retired(drops_.size());
  Indices candidates;
  const MergeIndex stacks(drops_, drop_merge_heads_, drop_merge_next_, merge_radius);
  const auto eligible = [&](const EntityProfile* value) {
    return value && !value->map_pickup && !(value->lifetime > 0 && elapsed_ >= value->lifetime);
  };
  const double idle_retry = crowded ? limits::drop_idle_retry_seconds * 2.0
                                    : limits::drop_idle_retry_seconds;
  bool merge_budget_exhausted = false;
  const auto merge_into = [&](std::size_t index) {
    if (retired[index]) return;
    auto* target = &drops_[index];
    auto* target_profile = profile(target->entity);
    if (!eligible(target_profile)) return;
    if (target->count == std::numeric_limits<std::uint32_t>::max()) {
      target->next_merge_time = elapsed_ + idle_retry;
      return;
    }
    // A kill can leave many owners' items in one cell. Sort only compatible
    // stacks, retaining oldest-first order for overflow and chained merges.
    candidates.clear();
    stacks.nearby(*target, [&](std::uint32_t i) {
      if (i == index || retired[i]) return;
      const auto& source = drops_[i];
      if (source.owner == target->owner && source.kind == target->kind &&
          source.rarity == target->rarity &&
          (source.position - target->position).squared_length() <= merge_radius_sq) {
        candidates.push_back(i);
      }
    });
    if (candidates.empty()) {
      const bool settled = (target->position - target->destination).squared_length() <= 1.0;
      target->next_merge_time = elapsed_ + (settled ? idle_retry : limits::drop_retry_seconds);
      return;
    }
    target->next_merge_time = elapsed_ + limits::drop_retry_seconds;
    std::sort(candidates.begin(), candidates.end());
    for (const auto i : candidates) {
      const auto& source = drops_[i];
      const auto* source_profile = profile(source.entity);
      if (!eligible(source_profile) ||
          source.count > std::numeric_limits<std::uint32_t>::max() - target->count) {
        continue;
      }
      target->count += source.count;
      target_profile->drop_count = static_cast<std::uint32_t>(target->count);
      if (target_profile->lifetime > 0) {
        const double merged_lifetime =
            source_profile->lifetime > 0
                ? std::max(target_profile->lifetime, source_profile->lifetime)
                : 0;
        target_profile->lifetime =
            merged_lifetime > 0 ? std::min(merged_lifetime, elapsed_ + mob_drop_lifetime) : 0;
      }
      record(event::DropMerged{source.count, target->entity, source.owner, target->key},
             source.entity, {}, target->position);
      retired[i] = 1;
      merged.push_back(source.entity);
      if (merged.size() >= max_drop_merges_per_tick) {
        target->next_merge_time = elapsed_ + std::max(dt, 0.001);
        merge_budget_exhausted = true;
        break;
      }
    }
  };
  for (auto block = due.rbegin(); block != due.rend(); ++block) {
    for (auto i = block->rbegin(); i != block->rend(); ++i) {
      if (merge_budget_exhausted) break;
      merge_into(*i);
    }
    if (merge_budget_exhausted) break;
  }
  if (merge_budget_exhausted && large_floor) next_drop_merge_sweep_ = elapsed_ + std::max(dt, 0.001);
  std::sort(merged.begin(), merged.end());
  erase_drops(merged);
}

void WorldInstance::collect_drops(const TickTasks& tasks) {
  if (drops_.empty()) return;
  struct Collector {
    const sim::PlayerRecord* player;
    core::Vec2 position;
    double radius;
    bool alive;
  };
  std::vector<Collector> collectors;
  collectors.reserve(players_.present().size());
  for (const auto& [account, player] : players_.present()) {
    const auto* body = store_.find(player.body);
    if (!body) continue;
    if (player.phase == sim::PlayerPhase::dead && player.controller.valid()) {
      collectors.push_back({&player, body->position, 0, false});
      continue;
    }
    if (player.phase != sim::PlayerPhase::alive || !body->alive) continue;
    const auto stats = player_stats(player.life);
    const auto radius = combat_rules_.pickup_radius * stats.pickup_multiplier +
                        stats.pickup_bonus + talent_stats(account).pickup;
    collectors.push_back({&player, body->position, radius, true});
  }
  const bool index_public = collectors.size() >= 16 && drops_.size() >= 32 &&
      std::ranges::any_of(drops_, [](const auto& d) { return !d.owner.valid(); });
  if (index_public) {
    // The contact pass has joined every reader of the previous snapshot.
    snapshot_grid_.clear();
    for (std::uint32_t i = 0; i < collectors.size(); ++i) {
      if (!collectors[i].alive) continue;
      snapshot_grid_.insert(i, core::aabb_around(collectors[i].position, collectors[i].radius));
    }
  }
  struct SplitCollectorEntry {
    core::AccountId owner;
    std::array<const Collector*, 3> parts{};
    std::size_t count{};
  };
  std::vector<SplitCollectorEntry> split_collectors;
  const auto find_collector = [&](core::AccountId account) -> const Collector* {
    const auto found = std::ranges::lower_bound(collectors, account, {},
        [](const Collector& entry) { return entry.player->account; });
    return found != collectors.end() && found->player->account == account ? &*found : nullptr;
  };
  if (!split_groups_.empty()) {
    split_collectors.reserve(split_groups_.size());
    for (const auto& [owner_acc, group] : split_groups_) {
      SplitCollectorEntry entry{owner_acc, {}, 0};
      for (const auto part_account : group.parts) {
        if (const auto* found = find_collector(part_account);
            found && entry.count < entry.parts.size()) {
          entry.parts[entry.count++] = found;
        }
      }
      split_collectors.push_back(entry);
    }
  }
  struct Claim {
    std::size_t index;
    EntityProfile* value;  // Null for expiration.
    const sim::PlayerRecord* player;  // Null for a retained death pickup.
  };
  using Claims = std::vector<Claim>;
  const auto blocks = tasks.collect<Claims>(drops_.size(), 512, [&](std::size_t i, Claims& claims) {
    auto& drop = drops_[i];
    auto* value = profile(drop.entity);
    if (!value) return;
    if (value->lifetime > 0 && elapsed_ >= value->lifetime) {
      if (!value->pickup_reserved) claims.push_back({i, nullptr, nullptr});
      return;
    }
    if (!value->map_pickup && !pickup_handler_ && !pickup_batch_) return;
    const Collector* owner{};
    std::array<const Collector*, 3> split_owners{};
    std::size_t split_owner_count{};
    if (drop.owner.valid() && !drop.death_pickup_life.valid()) {
      const SplitCollectorEntry* split_entry = nullptr;
      if (!split_collectors.empty()) {
        const auto it = std::ranges::lower_bound(split_collectors, drop.owner, {},
                                                 &SplitCollectorEntry::owner);
        if (it != split_collectors.end() && it->owner == drop.owner) {
          split_entry = &*it;
        }
      }
      if (split_entry) {
        if (split_entry->count == 0) return;
        split_owners = split_entry->parts;
        split_owner_count = split_entry->count;
        owner = split_owners[0];
        const bool any_alive = std::any_of(
            split_owners.begin(), split_owners.begin() + static_cast<std::ptrdiff_t>(split_owner_count),
            [](const Collector* entry) { return entry->alive; });
        if (!any_alive) {
          for (std::size_t s = 0; s < split_owner_count; ++s) {
            const auto* entry = split_owners[s];
            if ((entry->position - drop.position).squared_length() <=
                limits::death_pickup_radius * limits::death_pickup_radius) {
              drop.death_pickup_life = entry->player->life;
              drop.death_pickup_body = entry->player->body;
              if (!drop.pickup_attempted) value->next_action_time = elapsed_;
              break;
            }
          }
        }
      } else {
        owner = find_collector(drop.owner);
        if (!owner) return;
        // A private drop may arrive after death or while a write is pending.
        if (!owner->alive && (owner->position - drop.position).squared_length() <=
                                limits::death_pickup_radius * limits::death_pickup_radius) {
          drop.death_pickup_life = owner->player->life;
          drop.death_pickup_body = owner->player->body;
          if (!drop.pickup_attempted) value->next_action_time = elapsed_;
        }
      }
    }
    if (value->pickup_reserved || value->next_action_time > elapsed_) return;
    if (value->map_pickup) {
      for (const auto& collector : collectors) {
        if (!collector.alive ||
            (collector.position - drop.position).length() > player_radius + value->radius) {
          continue;
        }
        claims.push_back({i, value, collector.player});
        break;
      }
      return;
    }
    if (drop.death_pickup_life.valid()) {
      claims.push_back({i, value, nullptr});
      return;
    }
    const auto in_range = [&](const Collector& collector) {
      const auto delta = collector.position - drop.position;
      return collector.alive && std::abs(delta.x) <= collector.radius &&
             std::abs(delta.y) <= collector.radius &&
             delta.length() <= collector.radius;
    };
    const sim::PlayerRecord* winner{};
    if (split_owner_count > 0) {
      for (std::size_t s = 0; s < split_owner_count; ++s) {
        if (in_range(*split_owners[s])) {
          winner = split_owners[s]->player;
          break;
        }
      }
    } else if (owner) {
      if (in_range(*owner)) winner = owner->player;
    } else if (index_public) {
      // Grid traversal is unordered; the first account in registry order wins.
      auto best = collectors.size();
      snapshot_grid_.for_each(core::aabb_around(drop.position, 0), [&](std::uint32_t index) {
        if (index < best && in_range(collectors[index])) best = index;
      });
      if (best < collectors.size()) winner = collectors[best].player;
    } else {
      const auto found = std::ranges::find_if(collectors, in_range);
      if (found != collectors.end()) winner = found->player;
    }
    if (winner) claims.push_back({i, value, winner});
  });
  std::vector<core::EntityId> collected;
  for (const auto& block : blocks) {
    for (const auto& [index, value, player] : block) {
      auto& drop = drops_[index];
      if (value && value->map_pickup) {
        const auto credit = owner_account(player->account);
        pyramid_maps_.insert(credit);
        record(event::Pickup{{player->body, credit, player->life}, event::Pickup::PyramidMap{}},
               drop.entity, player->life, drop.position);
      } else if (value) {
        drop.pickup_attempted = true;
        pending_pickups_.push_back({drop, player ? owner_account(player->account) : drop.owner,
                                    player ? player->life : drop.death_pickup_life,
                                    player ? player->body : drop.death_pickup_body});
        value->pickup_reserved = true;
        continue;
      }
      collected.push_back(drop.entity);
    }
  }
  erase_drops(collected);
}

void WorldInstance::commit_pickups() {
  std::vector<PickupRequest> requests;
  std::vector<core::EntityId> collected;
  while (!pending_pickups_.empty()) {
    requests.clear();
    if (!submitted_pickups_) {
      submitted_pickups_ =
          pickup_batch_ ? std::min<std::size_t>(limits::maximum_reward_batch, pending_pickups_.size())
                        : 1;
      requests.reserve(submitted_pickups_);
      for (std::size_t i = 0; i < submitted_pickups_; ++i) {
        const auto& pickup = pending_pickups_[i];
        requests.push_back({pickup.account, &pickup.drop});
      }
    }
    std::optional<std::vector<bool>> results;
    try {
      if (pickup_batch_) {
        results = pickup_batch_(requests);
      } else {
        const auto& request = requests.front();
        results = std::vector<bool>{pickup_handler_(request.account, *request.drop)};
      }
    } catch (const std::exception&) {
      // An unconfirmed transaction must leave the original drop available for retry.
      results.emplace();
    }
    if (!results) break;
    collected.clear();
    collected.reserve(submitted_pickups_);
    for (std::size_t i = 0; i < submitted_pickups_; ++i) {
      const auto& [drop, account, life, body] = pending_pickups_.front();
      if (auto* value = profile(drop.entity)) {
        value->pickup_reserved = false;
        if (i < results->size() && (*results)[i]) {
          record(event::Pickup{{body, account, life}, event::Pickup::Item{drop.count, drop.key}},
                 drop.entity, life, drop.position);
          if (drop.kind == Petal::sacrifice && drop.rarity >= Rarity::super &&
              !drop.owner.valid()) {
            queue_chat(PetalFoundAnnouncement{drop.kind, drop.rarity, account});
          }
          collected.push_back(drop.entity);
        } else {
          value->next_action_time = elapsed_ + limits::drop_retry_seconds;
          record(event::PickupPending{{body, account, life}}, drop.entity, life, drop.position);
        }
      }
      pending_pickups_.pop_front();
    }
    erase_drops(collected);
    submitted_pickups_ = 0;
  }
}

core::EntityId WorldInstance::spawn_drop(Petal kind, Rarity rarity, core::Vec2 position,
                                         core::AccountId owner, std::uint64_t count) {
  const auto& definition = petal_definition(kind);
  (void)client_rarity(rarity);
  if (drops_.size() >= maximum_drops || !position.finite() || count == 0 ||
      count > std::numeric_limits<std::uint32_t>::max() ||
      drop_sequence_ == std::numeric_limits<std::uint64_t>::max()) {
    throw std::invalid_argument("Invalid or saturated world drop");
  }
  const auto entity = spawn_entity(EntityKind::drop, definition.name, position, 35, 1, owner);
  auto& value = profiles_.at(entity);
  value.rarity = rarity;
  value.petal = definition.kind;
  value.drop_count = static_cast<std::uint32_t>(count);
  const bool crowded = drops_.size() >= limits::drop_compact_threshold;
  value.lifetime = elapsed_ + (crowded && rarity <= Rarity::rare
                                   ? limits::drop_crowded_low_rarity_lifetime
                                   : mob_drop_lifetime);
  // Ordinary proximity collection waits for the native arrival animation.
  value.next_action_time = elapsed_ + limits::drop_action_cooldown_seconds;
  const auto key =
      drop_epoch_ + ":" + std::to_string(id_.value()) + ":drop:" + std::to_string(++drop_sequence_);
  const auto drop_idx = static_cast<std::uint32_t>(drops_.size());
  drops_.push_back({entity, rarity, position, owner, key, kind, count, position,
                    elapsed_ + limits::drop_retry_seconds});
  constexpr auto npos = std::numeric_limits<std::uint32_t>::max();
  if (entity.slot >= drop_index_by_slot_.size()) {
    drop_index_by_slot_.resize(entity.slot + 1, npos);
  }
  drop_index_by_slot_[entity.slot] = drop_idx;
  if (owner.valid()) {
    ++owner_drop_counts_[owner];
    owner_drop_entities_[owner].push_back(entity);
  }
  return entity;
}

bool WorldInstance::try_merge_or_evict_owner_drop(Petal kind, Rarity rarity, core::Vec2 position,
                                                  core::AccountId owner, std::uint64_t count,
                                                  std::size_t protected_from, bool high_rarity_mob,
                                                  bool& skip_spawn) {
  skip_spawn = false;
  if (!owner.valid() || count == 0 || catalog_->rift_mode()) return false;
  const auto count_it = owner_drop_counts_.find(owner);
  const std::size_t owned_drops = count_it == owner_drop_counts_.end() ? 0 : count_it->second;
  const bool crowded_world = drops_.size() >= limits::drop_compact_threshold;
  const bool over_owner_limit = owned_drops >= limits::drop_owner_soft_limit;
  if (!over_owner_limit && !crowded_world) return false;

  const auto list_it = owner_drop_entities_.find(owner);
  if (list_it == owner_drop_entities_.end() || list_it->second.empty()) return false;
  const auto& owned_ids = list_it->second;

  // Keep Super/Eternal/Unique drops (and non-capped high-rarity boss drops) localized
  // near the killed mob instead of silently folding into an old stack 600px away.
  const bool use_wide_merge =
      rarity < Rarity::super && (over_owner_limit || (!high_rarity_mob && crowded_world));
  const double radius = use_wide_merge ? limits::drop_wide_merge_radius : limits::drop_merge_radius;
  const double radius_sq = radius * radius;
  for (auto it = owned_ids.rbegin(); it != owned_ids.rend(); ++it) {
    const auto idx = find_drop_index(*it);
    if (!idx) continue;
    auto& existing = drops_[*idx];
    if (existing.kind != kind || existing.rarity != rarity || existing.pickup_attempted) {
      continue;
    }
    if ((existing.position - position).squared_length() > radius_sq) continue;
    auto* prof = profile(existing.entity);
    if (!prof || prof->map_pickup || prof->pickup_reserved ||
        (prof->lifetime > 0 && elapsed_ >= prof->lifetime)) {
      continue;
    }
    if (count > std::numeric_limits<std::uint32_t>::max() - existing.count) continue;
    existing.count += count;
    prof->drop_count = static_cast<std::uint32_t>(existing.count);
    if (prof->lifetime > 0) {
      const double fresh =
          elapsed_ + (crowded_world && rarity <= Rarity::rare
                          ? limits::drop_crowded_low_rarity_lifetime
                          : mob_drop_lifetime);
      prof->lifetime = std::max(prof->lifetime, fresh);
    }
    return true;
  }
  if (!over_owner_limit) return false;

  // Owner is at the per-map drop entity cap and no compatible stack exists nearby.
  // Evict their lowest-rarity oldest unreserved drop (never Super/Eternal/Unique or
  // higher rarity than the incoming drop) to make room without lagging the world.
  core::EntityId victim;
  Rarity victim_rarity = Rarity::unique;
  for (const auto id : owned_ids) {
    const auto idx = find_drop_index(id);
    if (!idx || *idx >= protected_from) continue;
    const auto& existing = drops_[*idx];
    if (existing.pickup_attempted) continue;
    if (existing.rarity >= Rarity::super || existing.rarity > rarity) continue;
    const auto* prof = profile(existing.entity);
    if (!prof || prof->map_pickup || prof->pickup_reserved) continue;
    if (!victim.valid() || existing.rarity < victim_rarity) {
      victim = existing.entity;
      victim_rarity = existing.rarity;
      if (victim_rarity == Rarity::common) break;
    }
  }
  if (victim.valid()) {
    erase_entity(victim);
    return false;
  }
  // All active drops for this owner are already higher rarity (or Super+):
  // suppress spawning low-rarity excess clutter instead of bypassing the cap.
  if (rarity < Rarity::super) {
    skip_spawn = true;
    return true;
  }
  return false;
}

bool WorldInstance::evict_map_drops_for(Rarity incoming_rarity, std::size_t protected_from,
                                        DropEvictionCache& cache) {
  if (catalog_->rift_mode() || drops_.size() < maximum_drops) return false;
  const std::size_t max_tier =
      incoming_rarity >= Rarity::super ? 7u : static_cast<std::size_t>(client_rarity(incoming_rarity));
  if (max_tier == 0) return false;
  if (!cache.ready) {
    const std::size_t scan_end = std::min(protected_from, drops_.size());
    for (std::size_t i = 0; i < scan_end; ++i) {
      const auto& existing = drops_[i];
      if (existing.pickup_attempted || existing.rarity >= Rarity::super) continue;
      const auto tier = static_cast<std::size_t>(client_rarity(existing.rarity));
      if (tier >= cache.buckets.size()) continue;
      const auto* prof = profile(existing.entity);
      if (!prof || prof->map_pickup || prof->pickup_reserved) continue;
      cache.buckets[tier].push_back(existing.entity);
    }
    cache.ready = true;
  }
  // Evict a batch of up to 256 oldest lowest-rarity drops in a single compaction
  // pass so a 100-player Eternal defeat at map capacity stays O(N) instead of O(N*M).
  constexpr std::size_t batch_limit = 256;
  std::vector<core::EntityId> victims;
  victims.reserve(batch_limit);
  for (std::size_t tier = 0; tier < max_tier && victims.size() < batch_limit; ++tier) {
    auto& bucket = cache.buckets[tier];
    auto& cursor = cache.cursors[tier];
    while (cursor < bucket.size() && victims.size() < batch_limit) {
      const auto id = bucket[cursor++];
      const auto idx = find_drop_index(id);
      if (!idx || *idx >= protected_from) continue;
      const auto& existing = drops_[*idx];
      if (existing.pickup_attempted || existing.rarity >= Rarity::super) continue;
      const auto* prof = profile(existing.entity);
      if (!prof || prof->map_pickup || prof->pickup_reserved) continue;
      victims.push_back(id);
    }
  }
  if (victims.empty()) return false;
  erase_drops(victims);
  return drops_.size() < maximum_drops;
}

void WorldInstance::spread_drops(std::size_t first_drop, core::Vec2 center) {
  if (first_drop >= drops_.size()) return;
  const auto count = drops_.size() - first_drop;
  if (count <= 1) return;
  for (std::size_t index = 0; index < count; ++index) {
    const double angle = tau * static_cast<double>(index) / static_cast<double>(count);
    drops_[first_drop + index].destination =
        map_->resolve_move(center, core::Vec2{std::cos(angle), std::sin(angle)} * 75, 35);
  }
}

core::EntityId WorldInstance::spawn_map_pickup(core::Vec2 position) {
  if ((map_->map_id() != "pyramid" && map_->map_id() != "br/pyramid") ||
      drops_.size() >= maximum_drops ||
      !position.finite() || map_->blocked(position, 35)) {
    throw std::invalid_argument("Invalid Pyramid Map pickup");
  }
  const auto entity = spawn_entity(EntityKind::drop, "Map", position, 35, 1);
  auto& value = profiles_.at(entity);
  value.map_pickup = true;
  value.next_action_time = elapsed_ + limits::drop_action_cooldown_seconds;
  const auto drop_idx = static_cast<std::uint32_t>(drops_.size());
  drops_.push_back({entity, Rarity::common, position, {}, "pyramid-map", Petal::none, 1,
                    position, elapsed_ + limits::drop_retry_seconds});
  constexpr auto npos = std::numeric_limits<std::uint32_t>::max();
  if (entity.slot >= drop_index_by_slot_.size()) {
    drop_index_by_slot_.resize(entity.slot + 1, npos);
  }
  drop_index_by_slot_[entity.slot] = drop_idx;
  return entity;
}

}  // namespace florr::world
