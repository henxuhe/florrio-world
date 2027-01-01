#pragma once

#include "store/guests.hpp"

namespace florr::store {

// Shared account queries run under the caller's store lock and transaction.
bool bounded_text(const std::string& value, std::size_t maximum);
bool valid_nickname(const std::string& value);
bool administrator(sqlite3* db, const std::string& token);
bool has_profile(sqlite3* db, const std::string& token);
std::int64_t owned(sqlite3* db, const std::string& token, std::int64_t type, int rarity);
std::int64_t usable_owned(sqlite3* db, const std::string& token, std::int64_t type, int rarity);
NpcResult transfer_unique_ownership(sqlite3* db, std::uint32_t type, const std::string& account,
                                    double now, double ready_at);
std::map<std::uint32_t, std::uint32_t> unique_fixed_cooldowns(sqlite3* db);
void set_balance(sqlite3* db, const std::string& token, std::int64_t type, int rarity,
                 std::int64_t count);
void insert_equipment(sqlite3* db, const std::string& token, std::uint32_t slot, std::int64_t type,
                      int rarity);
std::vector<EquipmentEntry> read_equipment(sqlite3* db, const std::string& token);
std::uint32_t read_equipment_slots(sqlite3* db, const std::string& token);
core::TalentSet read_talents(sqlite3* db, const std::string& token);
enum class InventoryCheck {
  required,
  already_owned
};
void remap_equipment(sqlite3* db, const std::string& token, std::uint32_t old_slots,
                     std::uint32_t new_slots, InventoryCheck check);
std::int64_t capture_profile_snapshot_locked(sqlite3* db, const std::string& account,
                                             std::string_view reason, std::string_view summary,
                                             std::int64_t now_ms, std::int64_t min_interval_ms = 0,
                                             bool force_if_same_version = false);

}  // namespace florr::store
