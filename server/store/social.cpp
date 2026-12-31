#include "store/guests.hpp"
#include "store/transient.hpp"

#include "store/account_queries.hpp"
#include "store/sqlite.hpp"
#include "core/rng.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <map>

namespace florr::store {
SocialSettings Guests::social_settings(const std::string& token) const {
  std::lock_guard lock(mutex_);
  if (memory_) {
    const auto* account = memory_->find(token);
    return account ? account->social : SocialSettings{false, false, false, false, false, false, true};
  }
  SocialSettings result;
  Statement query(db_,
                  "SELECT auto_join_squads,receive_squad_invites,local_chat,whispers,"
                  "squad_chat,guild_chat,super_craft_chat FROM social_settings WHERE account=?1",
                  token);
  if (query.step() == SQLITE_ROW) {
    result.auto_join_squads = sqlite3_column_int(query.value, 0) != 0;
    result.receive_squad_invites = sqlite3_column_int(query.value, 1) != 0;
    result.local_chat = sqlite3_column_int(query.value, 2) != 0;
    result.whispers = sqlite3_column_int(query.value, 3) != 0;
    result.squad_chat = sqlite3_column_int(query.value, 4) != 0;
    result.guild_chat = sqlite3_column_int(query.value, 5) != 0;
    result.super_craft_chat = sqlite3_column_int(query.value, 6) != 0;
  }
  return result;
}

bool Guests::save_social_settings(const std::string& token, const SocialSettings& settings) {
  std::lock_guard lock(mutex_);
  if (memory_) {
    if (auto* account = memory_->find(token)) {
      account->social = {false, false, false, false, false, false, settings.super_craft_chat};
      return true;
    }
    return false;
  }
  Transaction transaction(db_);
  if (!has_profile(db_, token)) {
    return false;
  }
  run(db_,
      "INSERT INTO social_settings(account,auto_join_squads,receive_squad_invites,"
      "local_chat,whispers,squad_chat,guild_chat,super_craft_chat) VALUES(?1,?2,?3,?4,?5,?6,?7,?8) "
      "ON CONFLICT(account) DO UPDATE SET "
      "auto_join_squads=excluded.auto_join_squads,"
      "receive_squad_invites=excluded.receive_squad_invites,"
      "local_chat=excluded.local_chat,whispers=excluded.whispers,"
      "squad_chat=excluded.squad_chat,guild_chat=excluded.guild_chat,"
      "super_craft_chat=excluded.super_craft_chat",
      token, settings.auto_join_squads, settings.receive_squad_invites, settings.local_chat,
      settings.whispers, settings.squad_chat, settings.guild_chat, settings.super_craft_chat);
  transaction.commit();
  return true;
}

namespace {
constexpr auto guild_tag_query =
    "SELECT CASE WHEN p.tag IS NOT NULL AND p.tag<>'' THEN p.tag || '/' || g.tag ELSE g.tag END "
    "FROM guild_members m JOIN guilds g ON g.id=m.guild_id "
    "LEFT JOIN guild_affiliations a ON a.guild_id=g.id "
    "LEFT JOIN guilds p ON p.id=a.parent_guild_id WHERE m.account=?1";

std::string member_guild(sqlite3* db, const std::string& account) {
  Statement query(db, "SELECT guild_id FROM guild_members WHERE account=?1", account);
  return query.step() == SQLITE_ROW ? column_text(query.value, 0) : std::string{};
}

GuildSquadPolicy decode_squad_policy(int value) {
  if (value == 1) return GuildSquadPolicy::outbound_only;
  if (value == 2) return GuildSquadPolicy::whitelist;
  return GuildSquadPolicy::open;
}

struct GuildReader {
  struct AllianceCache {
    std::string root_name;
    std::string root_tag;
    std::vector<std::string> sub_guild_names;
    std::vector<std::string> sub_guild_tags;
    std::vector<GuildMember> alliance_members;
    std::map<std::string, GuildSquadRule> alliance_squad_rules;
  };
  sqlite3* db;
  Statement query{db,
                  "SELECT g.id,g.name,g.tag,g.motd,g.leader,COALESCE(a.parent_guild_id,''),"
                  "COALESCE(sp.policy,0) "
                  "FROM guilds g LEFT JOIN guild_affiliations a ON a.guild_id=g.id "
                  "LEFT JOIN guild_squad_policies sp ON sp.guild_id=g.id WHERE g.id=?1"};
  Statement children_query{db,
                           "SELECT g.id,g.name,g.tag,g.leader,COALESCE(sp.policy,0) "
                           "FROM guild_affiliations a JOIN guilds g ON g.id=a.guild_id "
                           "LEFT JOIN guild_squad_policies sp ON sp.guild_id=g.id "
                           "WHERE a.parent_guild_id=?1 "
                           "ORDER BY g.name COLLATE NOCASE,g.name,g.id"};
  Statement whitelist_query{db,
                            "SELECT w.allowed_guild_id,g.tag,g.name "
                            "FROM guild_squad_whitelist w "
                            "JOIN guilds g ON g.id=w.allowed_guild_id "
                            "WHERE w.guild_id=?1 "
                            "ORDER BY g.name COLLATE NOCASE,g.name,g.id"};
  Statement members{db, "SELECT p.account,p.name,p.experience,(o.account IS NOT NULL) "
                        "FROM guild_members m "
                        "JOIN profiles p ON p.account=m.account "
                        "LEFT JOIN guild_officers o ON o.account=m.account AND o.guild_id=m.guild_id "
                        "WHERE m.guild_id=?1 "
                        "ORDER BY p.name COLLATE NOCASE,p.name,p.account"};
  std::map<std::string, AllianceCache> alliance_cache;
  explicit GuildReader(sqlite3* database) : db(database) {}

  void load_whitelist(const std::string& guild_id, std::vector<std::string>& ids,
                      std::vector<std::string>* labels = nullptr) {
    ids.clear();
    if (labels) labels->clear();
    whitelist_query.bind(1, guild_id);
    while (whitelist_query.step() == SQLITE_ROW) {
      ids.push_back(column_text(whitelist_query.value, 0));
      if (labels) {
        labels->push_back("[" + column_text(whitelist_query.value, 1) + "] " +
                          column_text(whitelist_query.value, 2));
      }
    }
    check(sqlite3_reset(whitelist_query.value), db);
  }

  void load_direct_members(const std::string& guild_id, const std::string& guild_name,
                           const std::string& guild_tag, const std::string& guild_leader,
                           bool is_sub_guild, std::vector<GuildMember>& out) {
    members.bind(1, guild_id);
    while (members.step() == SQLITE_ROW) {
      const auto account = column_text(members.value, 0);
      const bool is_leader = account == guild_leader;
      const bool officer = !is_leader && sqlite3_column_int(members.value, 3) != 0;
      out.push_back({account, column_text(members.value, 1),
                     sqlite3_column_int64(members.value, 2), officer, guild_id, guild_name,
                     guild_tag, is_sub_guild, is_leader});
    }
    check(sqlite3_reset(members.value), db);
  }

  std::optional<Guild> read(const std::string& id) {
    query.bind(1, id);
    if (query.step() != SQLITE_ROW) {
      check(sqlite3_reset(query.value), db);
      return std::nullopt;
    }
    Guild result;
    result.id = column_text(query.value, 0);
    result.name = column_text(query.value, 1);
    result.tag = column_text(query.value, 2);
    result.motd = column_text(query.value, 3);
    result.leader = column_text(query.value, 4);
    result.parent_guild_id = column_text(query.value, 5);
    result.squad_policy = decode_squad_policy(sqlite3_column_int(query.value, 6));
    check(sqlite3_reset(query.value), db);

    load_whitelist(result.id, result.squad_whitelist_ids, &result.squad_whitelist_labels);
    const bool is_sub = !result.parent_guild_id.empty();
    load_direct_members(result.id, result.name, result.tag, result.leader, is_sub, result.members);

    const std::string root_id = is_sub ? result.parent_guild_id : result.id;
    if (const auto cached = alliance_cache.find(root_id); cached != alliance_cache.end()) {
      if (is_sub) {
        result.parent_guild_name = cached->second.root_name;
        result.parent_guild_tag = cached->second.root_tag;
      } else {
        result.sub_guild_names = cached->second.sub_guild_names;
        result.sub_guild_tags = cached->second.sub_guild_tags;
      }
      result.alliance_members = cached->second.alliance_members;
      result.alliance_squad_rules = cached->second.alliance_squad_rules;
      return result;
    }

    struct SubInfo {
      std::string id, name, tag, leader;
      GuildSquadPolicy policy{GuildSquadPolicy::open};
    };
    std::vector<SubInfo> subs;
    children_query.bind(1, root_id);
    while (children_query.step() == SQLITE_ROW) {
      subs.push_back({column_text(children_query.value, 0), column_text(children_query.value, 1),
                      column_text(children_query.value, 2), column_text(children_query.value, 3),
                      decode_squad_policy(sqlite3_column_int(children_query.value, 4))});
    }
    check(sqlite3_reset(children_query.value), db);

    // Standalone guilds (no parent and no sub-guilds) skip alliance assembly completely.
    if (!is_sub && subs.empty()) {
      result.alliance_squad_rules.emplace(
          result.id, GuildSquadRule{result.squad_policy, result.squad_whitelist_ids});
      return result;
    }

    AllianceCache cache;
    std::string root_leader;
    if (!is_sub) {
      cache.root_name = result.name;
      cache.root_tag = result.tag;
      root_leader = result.leader;
      cache.alliance_members = result.members;
      cache.alliance_squad_rules.emplace(
          result.id, GuildSquadRule{result.squad_policy, result.squad_whitelist_ids});
    } else {
      GuildSquadPolicy root_policy = GuildSquadPolicy::open;
      query.bind(1, root_id);
      if (query.step() == SQLITE_ROW) {
        cache.root_name = column_text(query.value, 1);
        cache.root_tag = column_text(query.value, 2);
        root_leader = column_text(query.value, 4);
        root_policy = decode_squad_policy(sqlite3_column_int(query.value, 6));
      }
      check(sqlite3_reset(query.value), db);
      if (!cache.root_name.empty()) {
        load_direct_members(root_id, cache.root_name, cache.root_tag, root_leader, false,
                            cache.alliance_members);
        std::vector<std::string> root_wl;
        load_whitelist(root_id, root_wl);
        cache.alliance_squad_rules.emplace(root_id, GuildSquadRule{root_policy, std::move(root_wl)});
      }
    }
    cache.sub_guild_names.reserve(subs.size());
    cache.sub_guild_tags.reserve(subs.size());
    for (const auto& sub : subs) {
      cache.sub_guild_names.push_back(sub.name);
      cache.sub_guild_tags.push_back(sub.tag);
      if (sub.id == result.id) {
        cache.alliance_members.insert(cache.alliance_members.end(), result.members.begin(),
                                      result.members.end());
        cache.alliance_squad_rules.emplace(
            result.id, GuildSquadRule{result.squad_policy, result.squad_whitelist_ids});
      } else {
        load_direct_members(sub.id, sub.name, sub.tag, sub.leader, true, cache.alliance_members);
        std::vector<std::string> sub_wl;
        load_whitelist(sub.id, sub_wl);
        cache.alliance_squad_rules.emplace(sub.id, GuildSquadRule{sub.policy, std::move(sub_wl)});
      }
    }
    if (is_sub) {
      result.parent_guild_name = cache.root_name;
      result.parent_guild_tag = cache.root_tag;
    } else {
      result.sub_guild_names = cache.sub_guild_names;
      result.sub_guild_tags = cache.sub_guild_tags;
    }
    result.alliance_members = cache.alliance_members;
    result.alliance_squad_rules = cache.alliance_squad_rules;
    alliance_cache.emplace(root_id, std::move(cache));
    return result;
  }
};

std::optional<Guild> read_guild(sqlite3* db, const std::string& id) {
  if (id.empty()) return std::nullopt;
  return GuildReader(db).read(id);
}

std::size_t alliance_member_count(sqlite3* db, const std::string& guild_id) {
  Statement root_query(
      db,
      "SELECT COALESCE(a.parent_guild_id, g.id) FROM guilds g "
      "LEFT JOIN guild_affiliations a ON a.guild_id=g.id WHERE g.id=?1",
      guild_id);
  if (root_query.step() != SQLITE_ROW) return 0;
  const auto root_id = column_text(root_query.value, 0);
  Statement count_query(
      db,
      "SELECT count(*) FROM guild_members m "
      "LEFT JOIN guild_affiliations a ON a.guild_id=m.guild_id "
      "WHERE m.guild_id=?1 OR a.parent_guild_id=?1",
      root_id);
  return count_query.step() == SQLITE_ROW
             ? static_cast<std::size_t>(sqlite3_column_int64(count_query.value, 0))
             : 0;
}

std::string lower_ascii_copy(std::string_view input) {
  std::string out(input);
  for (auto& ch : out) {
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
  }
  return out;
}

std::optional<std::string> social_name(sqlite3* db, const std::string& account) {
  Statement query(db, "SELECT name FROM profiles WHERE account=?1", account);
  if (query.step() != SQLITE_ROW) {
    return std::nullopt;
  }
  return column_text(query.value, 0);
}

std::int64_t social_now(sqlite3* db) {
  Statement query(db, "SELECT CAST(strftime('%s','now') AS INTEGER)");
  query.step();
  return sqlite3_column_int64(query.value, 0);
}

bool valid_guild_tag(const std::string& tag) {
  return tag.size() >= 2 && tag.size() <= 4 &&
         std::all_of(tag.begin(), tag.end(), [](unsigned char ch) {
           return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9');
         });
}

bool is_guild_officer(const Guild& guild, const std::string& account) {
  for (const auto& member : guild.members) {
    if (member.account == account) return member.officer && account != guild.leader;
  }
  return false;
}

std::size_t guild_officer_count(const Guild& guild) {
  std::size_t count{};
  for (const auto& member : guild.members) {
    if (member.officer && member.account != guild.leader) ++count;
  }
  return count;
}

// Check permissions and the affected membership under the same write lock as the change.
SocialResult as_guild_leader(sqlite3* db, const std::string& actor, auto change,
                             const std::string* required_member = nullptr) {
  Transaction transaction(db);
  const auto guild = read_guild(db, member_guild(db, actor));
  if (!guild) {
    return {false, SocialError::not_in_guild};
  }
  if (guild->leader != actor) {
    return {false, SocialError::must_be_leader};
  }
  if (required_member && member_guild(db, *required_member) != guild->id) {
    return {false, SocialError::target_not_in_guild};
  }
  if (const auto error = change(*guild); error != SocialError::none) {
    return {false, error};
  }
  transaction.commit();
  return {true, {}};
}

SocialResult as_guild_manager(sqlite3* db, const std::string& actor, auto change,
                              const std::string* required_member = nullptr) {
  Transaction transaction(db);
  const auto guild = read_guild(db, member_guild(db, actor));
  if (!guild) {
    return {false, SocialError::not_in_guild};
  }
  if (guild->leader != actor && !is_guild_officer(*guild, actor)) {
    return {false, SocialError::must_be_leader_or_officer};
  }
  if (required_member && member_guild(db, *required_member) != guild->id) {
    return {false, SocialError::target_not_in_guild};
  }
  if (const auto error = change(*guild); error != SocialError::none) {
    return {false, error};
  }
  transaction.commit();
  return {true, {}};
}

SocialError guild_join_error(sqlite3* db, const std::string& actor,
                             SocialError missing = SocialError::unknown_account) {
  const auto name = social_name(db, actor);
  if (!name) {
    return missing;
  }
  if (name->empty()) {
    return SocialError::name_required;
  }
  if (!member_guild(db, actor).empty()) {
    return SocialError::already_in_guild;
  }
  return SocialError::none;
}

void join_guild(sqlite3* db, const std::string& actor, const std::string& id) {
  run(db, "INSERT INTO guild_members(account,guild_id) VALUES(?1,?2)", actor, id);
  run(db, "DELETE FROM guild_invites WHERE account=?1", actor);
}
}  // namespace

std::optional<std::string> Guests::account_by_name(const std::string& value) const {
  std::lock_guard lock(mutex_);
  if (memory_) {
    for (const auto& [token, account] : memory_->accounts) {
      if (account.name == value) return token;
    }
    return {};
  }
  Statement query(db_, "SELECT account FROM profiles WHERE name=?1 COLLATE NOCASE", value);
  if (query.step() != SQLITE_ROW) {
    return std::nullopt;
  }
  return column_text(query.value, 0);
}

std::optional<std::string> Guests::account_by_public_id(const std::string& id) const {
  if (id.size() != 64 || id.find_first_not_of("0123456789abcdef") != std::string::npos) {
    return std::nullopt;
  }
  std::lock_guard lock(mutex_);
  if (memory_) {
    for (const auto& [token, account] : memory_->accounts) {
      if (public_account_id(token) == id) return token;
    }
    return {};
  }
  if (const auto found = public_id_index_.find(id); found != public_id_index_.end()) {
    if (has_profile(db_, found->second)) {
      return found->second;
    }
    public_id_index_.erase(found);
  }
  Statement max_query(db_, "SELECT COALESCE(MAX(rowid),0) FROM profiles");
  const auto max_rowid =
      max_query.step() == SQLITE_ROW ? sqlite3_column_int64(max_query.value, 0) : 0;
  if (max_rowid < public_id_indexed_rowid_) {
    public_id_index_.clear();
    public_id_indexed_rowid_ = 0;
  }
  if (max_rowid > public_id_indexed_rowid_) {
    Statement query(db_, "SELECT rowid,account FROM profiles WHERE rowid>?1 ORDER BY rowid",
                    public_id_indexed_rowid_);
    while (query.step() == SQLITE_ROW) {
      public_id_indexed_rowid_ = sqlite3_column_int64(query.value, 0);
      auto account = column_text(query.value, 1);
      public_id_index_[public_account_id(account)] = std::move(account);
    }
    if (const auto found = public_id_index_.find(id); found != public_id_index_.end()) {
      if (has_profile(db_, found->second)) {
        return found->second;
      }
      public_id_index_.erase(found);
    }
  }
  return std::nullopt;
}

PublishProfiles Guests::publish_profiles(std::span<const std::string> accounts,
                                        std::span<const std::string> guild_tag_accounts) const {
  PublishProfiles profiles;
  if (accounts.empty() && guild_tag_accounts.empty()) {
    return profiles;
  }
  std::lock_guard lock(mutex_);
  if (memory_) {
    for (const auto& token : accounts) {
      const auto* account = memory_->find(token);
      profiles[token].version = account ? account->version : 0;
    }
    for (const auto& token : guild_tag_accounts) profiles.try_emplace(token);
    return profiles;
  }
  // Hold the WAL read lock once per batch. Release it before world projection
  // or any transfer writes, and share a single roster among guild members.
  Transaction snapshot(db_, Transaction::Mode::read);
  Statement query(db_, "SELECT p.version,m.guild_id,g.tag,g.name,a.is_admin FROM profiles p "
                       "JOIN guests a ON a.token=p.account "
                       "LEFT JOIN guild_members m ON m.account=p.account "
                       "LEFT JOIN guild_invites i ON i.account=p.account AND "
                       "i.expires_at>CAST(strftime('%s','now') AS INTEGER) "
                       "LEFT JOIN guilds g ON g.id=i.guild_id WHERE p.account=?1");
  std::map<std::string, std::shared_ptr<const Guild>> guilds;
  std::optional<GuildReader> reader;
  for (const auto& account : accounts) {
    auto& profile = profiles[account];
    query.bind(1, account);
    if (query.step() == SQLITE_ROW) {
      profile.version = static_cast<std::uint64_t>(sqlite3_column_int64(query.value, 0));
      if (const auto id = column_text(query.value, 1); !id.empty()) {
        auto [it, inserted] = guilds.try_emplace(id);
        if (inserted) {
          if (!reader) reader.emplace(db_);
          if (auto guild = reader->read(id)) {
            it->second = std::make_shared<Guild>(std::move(*guild));
          }
        }
        profile.guild = it->second;
      }
      profile.invite_tag = column_text(query.value, 2);
      profile.invite_name = column_text(query.value, 3);
      profile.administrator = sqlite3_column_int(query.value, 4) != 0;
    }
    check(sqlite3_reset(query.value), db_);
  }
  if (!guild_tag_accounts.empty()) {
    Statement tags(db_, guild_tag_query);
    for (const auto& account : guild_tag_accounts) {
      auto [profile, inserted] = profiles.try_emplace(account);
      if (!inserted) continue;
      tags.bind(1, account);
      if (tags.step() == SQLITE_ROW)
        profile->second.standalone_guild_tag = column_text(tags.value, 0);
      check(sqlite3_reset(tags.value), db_);
    }
  }
  snapshot.commit();
  return profiles;
}

std::optional<Guild> Guests::guild(const std::string& token) const {
  if (memory_) return {};
  std::lock_guard lock(mutex_);
  return read_guild(db_, member_guild(db_, token));
}

std::string Guests::guild_tag(const std::string& token) const {
  if (memory_) return {};
  std::lock_guard lock(mutex_);
  Statement query(db_, guild_tag_query, token);
  return query.step() == SQLITE_ROW ? column_text(query.value, 0) : std::string{};
}

std::uint64_t Guests::guild_revision() const {
  std::lock_guard lock(mutex_);
  return guild_revision_;
}

std::optional<Guild> Guests::guild_invite(const std::string& token) const {
  if (memory_) return {};
  std::lock_guard lock(mutex_);
  Statement query(db_,
                  "SELECT guild_id FROM guild_invites WHERE account=?1 AND "
                  "expires_at>CAST(strftime('%s','now') AS INTEGER)",
                  token);
  if (query.step() != SQLITE_ROW) {
    return std::nullopt;
  }
  return read_guild(db_, column_text(query.value, 0));
}

SocialResult Guests::create_guild(const std::string& actor, const std::string& name_value,
                                  const std::string& tag) {
  if (memory_) return {false, SocialError::not_in_guild};
  if (!valid_nickname(name_value)) {
    return {false, SocialError::invalid_guild_name};
  }
  if (!valid_guild_tag(tag)) {
    return {false, SocialError::invalid_guild_tag};
  }
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  if (const auto error = guild_join_error(db_, actor); error != SocialError::none) {
    return {false, error};
  }
  Statement taken(db_, "SELECT id FROM guilds WHERE tag=?1 COLLATE NOCASE", tag);
  if (taken.step() == SQLITE_ROW) {
    return {false, SocialError::guild_tag_taken};
  }
  const auto id = core::random_token();
  run(db_, "INSERT INTO guilds(id,name,tag,leader) VALUES(?1,?2,?3,?4)", id, name_value, tag,
      actor);
  join_guild(db_, actor, id);
  transaction.commit();
  ++guild_revision_;
  return {true, {}};
}

SocialResult Guests::invite_guild(const std::string& actor, const std::string& target,
                                  std::int64_t lifetime_seconds) {
  if (memory_) return {false, SocialError::not_in_guild};
  if (actor == target) {
    return {false, SocialError::target_self};
  }
  if (lifetime_seconds < 1 || lifetime_seconds > 86400) {
    return {false, SocialError::invalid_invite_lifetime};
  }
  std::lock_guard lock(mutex_);
  return as_guild_manager(db_, actor, [&](const Guild& guild) {
    if (alliance_member_count(db_, guild.id) >= limits::maximum_guild_members) {
      return SocialError::guild_full;
    }
    if (const auto error = guild_join_error(db_, target, SocialError::target_not_found);
        error != SocialError::none) {
      return error;
    }
    const auto now = social_now(db_);
    Statement pending(db_, "SELECT expires_at FROM guild_invites WHERE account=?1", target);
    if (pending.step() == SQLITE_ROW && sqlite3_column_int64(pending.value, 0) > now) {
      return SocialError::pending_guild_invite;
    }
    run(db_,
        "INSERT INTO guild_invites(account,guild_id,expires_at) VALUES(?1,?2,?3) "
        "ON CONFLICT(account) DO UPDATE SET guild_id=excluded.guild_id, "
        "expires_at=excluded.expires_at",
        target, guild.id, now + lifetime_seconds);
    return SocialError::none;
  });
}

SocialResult Guests::accept_guild(const std::string& actor) {
  if (memory_) return {false, SocialError::not_in_guild};
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  if (const auto error = guild_join_error(db_, actor); error != SocialError::none) {
    return {false, error};
  }
  Statement invite(db_,
                   "SELECT guild_id FROM guild_invites WHERE account=?1 AND "
                   "expires_at>CAST(strftime('%s','now') AS INTEGER)",
                   actor);
  if (invite.step() != SQLITE_ROW) {
    return {false, SocialError::guild_invite_expired};
  }
  const auto current = read_guild(db_, column_text(invite.value, 0));
  if (!current) {
    return {false, SocialError::guild_invite_expired};
  }
  if (alliance_member_count(db_, current->id) >= limits::maximum_guild_members) {
    return {false, SocialError::guild_full};
  }
  join_guild(db_, actor, current->id);
  transaction.commit();
  ++guild_revision_;
  return {true, {}};
}

SocialResult Guests::leave_guild(const std::string& actor) {
  if (memory_) return {false, SocialError::not_in_guild};
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  const auto current = read_guild(db_, member_guild(db_, actor));
  if (!current) {
    return {false, SocialError::not_in_guild};
  }
  if (current->leader == actor) {
    if (current->members.size() != 1) {
      return {false, SocialError::leader_cannot_leave};
    }
    run(db_, "DELETE FROM guilds WHERE id=?1", current->id);
  } else {
    run(db_, "DELETE FROM guild_members WHERE account=?1", actor);
  }
  transaction.commit();
  ++guild_revision_;
  return {true, {}};
}

SocialResult Guests::kick_guild(const std::string& actor, const std::string& target) {
  if (memory_) return {false, SocialError::not_in_guild};
  if (actor == target) {
    return {false, SocialError::guild_cannot_kick_self};
  }
  std::lock_guard lock(mutex_);
  const auto result = as_guild_manager(
      db_, actor,
      [&](const Guild& guild) {
        if (actor != guild.leader &&
            (target == guild.leader || is_guild_officer(guild, target))) {
          return SocialError::cannot_kick_officer_or_leader;
        }
        run(db_, "DELETE FROM guild_members WHERE account=?1", target);
        return SocialError::none;
      },
      &target);
  if (result.committed) {
    ++guild_revision_;
  }
  return result;
}

SocialResult Guests::transfer_guild(const std::string& actor, const std::string& target) {
  if (memory_) return {false, SocialError::not_in_guild};
  if (actor == target) {
    return {false, SocialError::target_self};
  }
  std::lock_guard lock(mutex_);
  const auto result = as_guild_leader(
      db_, actor,
      [&](const Guild& guild) {
        run(db_, "UPDATE guilds SET leader=?1 WHERE id=?2", target, guild.id);
        run(db_, "DELETE FROM guild_officers WHERE account=?1", target);
        return SocialError::none;
      },
      &target);
  if (result.committed) {
    ++guild_revision_;
  }
  return result;
}

SocialResult Guests::set_guild_officer(const std::string& actor, const std::string& target,
                                       bool officer) {
  if (memory_) return {false, SocialError::not_in_guild};
  if (actor == target) {
    return {false, SocialError::target_self};
  }
  std::lock_guard lock(mutex_);
  const auto result = as_guild_leader(
      db_, actor,
      [&](const Guild& guild) {
        const bool current = is_guild_officer(guild, target);
        if (officer) {
          if (current) return SocialError::already_officer;
          if (guild_officer_count(guild) >= limits::maximum_guild_officers) {
            return SocialError::officer_limit_reached;
          }
          run(db_,
              "INSERT INTO guild_officers(account,guild_id) VALUES(?1,?2) "
              "ON CONFLICT(account) DO UPDATE SET guild_id=excluded.guild_id",
              target, guild.id);
        } else {
          if (!current) return SocialError::not_officer;
          run(db_, "DELETE FROM guild_officers WHERE account=?1", target);
        }
        return SocialError::none;
      },
      &target);
  if (result.committed) {
    ++guild_revision_;
  }
  return result;
}

SocialResult Guests::set_guild_motd(const std::string& actor, const std::string& text) {
  if (memory_) return {false, SocialError::not_in_guild};
  if (!core::valid_guild_motd(text)) {
    return {false, SocialError::invalid_guild_motd};
  }
  std::lock_guard lock(mutex_);
  return as_guild_manager(db_, actor, [&](const Guild& guild) {
    run(db_, "UPDATE guilds SET motd=?1 WHERE id=?2", text, guild.id);
    return SocialError::none;
  });
}

GuildMergeResult Guests::merge_guilds(const std::string& target_leader,
                                      const std::string& source_leader) {
  GuildMergeResult result;
  if (memory_) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  if (target_leader == source_leader) {
    result.error = SocialError::target_self;
    return result;
  }
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  const auto target = read_guild(db_, member_guild(db_, target_leader));
  const auto source = read_guild(db_, member_guild(db_, source_leader));
  if (!target || !source) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  if (target->leader != target_leader || source->leader != source_leader) {
    result.error = SocialError::must_be_leader;
    return result;
  }
  if (target->id == source->id) {
    result.error = SocialError::already_in_guild;
    return result;
  }
  // Enforce a flat 1-level parent -> sub-guild hierarchy (no nesting or cycles).
  if (!target->parent_guild_id.empty() || !source->parent_guild_id.empty()) {
    result.error = SocialError::guild_already_affiliated;
    return result;
  }
  if (!source->sub_guild_names.empty()) {
    result.error = SocialError::guild_has_affiliates;
    return result;
  }
  const auto target_total = alliance_member_count(db_, target->id);
  if (target_total + source->members.size() > limits::maximum_guild_members) {
    result.error = SocialError::guild_full;
    return result;
  }
  result.target_guild_name = target->name;
  result.target_guild_tag = target->tag;
  result.source_guild_name = source->name;
  result.source_guild_tag = source->tag;
  result.migrated_accounts.reserve(source->members.size());
  for (const auto& member : source->members) {
    result.migrated_accounts.push_back(member.account);
  }
  run(db_, "INSERT INTO guild_affiliations(guild_id,parent_guild_id) VALUES(?1,?2)",
      source->id, target->id);
  if (const auto updated = read_guild(db_, target->id)) {
    const auto& combined = updated->roster_members();
    result.alliance_accounts.reserve(combined.size());
    for (const auto& member : combined) {
      result.alliance_accounts.push_back(member.account);
    }
  }
  transaction.commit();
  ++guild_revision_;
  result.committed = true;
  return result;
}

GuildMergeResult Guests::unmerge_guild(const std::string& actor, std::string_view sub_guild_query) {
  GuildMergeResult result;
  if (memory_) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  const auto current = read_guild(db_, member_guild(db_, actor));
  if (!current) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  if (current->leader != actor) {
    result.error = SocialError::must_be_leader;
    return result;
  }
  const auto& before_members = current->roster_members();
  result.alliance_accounts.reserve(before_members.size());
  for (const auto& member : before_members) {
    result.alliance_accounts.push_back(member.account);
  }

  if (!current->parent_guild_id.empty()) {
    result.target_guild_name = current->parent_guild_name;
    result.target_guild_tag = current->parent_guild_tag;
    result.source_guild_name = current->name;
    result.source_guild_tag = current->tag;
    result.migrated_accounts.reserve(current->members.size());
    for (const auto& member : current->members) {
      result.migrated_accounts.push_back(member.account);
    }
    run(db_, "DELETE FROM guild_affiliations WHERE guild_id=?1", current->id);
    transaction.commit();
    ++guild_revision_;
    result.committed = true;
    return result;
  }

  struct SubGuildRow {
    std::string id, name, tag, leader, leader_name;
  };
  std::vector<SubGuildRow> children;
  {
    Statement query(db_,
                    "SELECT g.id,g.name,g.tag,g.leader,COALESCE(p.name,'') "
                    "FROM guild_affiliations a "
                    "JOIN guilds g ON g.id=a.guild_id "
                    "LEFT JOIN profiles p ON p.account=g.leader "
                    "WHERE a.parent_guild_id=?1 "
                    "ORDER BY g.name COLLATE NOCASE,g.name,g.id",
                    current->id);
    while (query.step() == SQLITE_ROW) {
      children.push_back({column_text(query.value, 0), column_text(query.value, 1),
                          column_text(query.value, 2), column_text(query.value, 3),
                          column_text(query.value, 4)});
    }
  }
  if (children.empty()) {
    result.error = SocialError::guild_not_affiliated;
    return result;
  }
  result.available_sub_guilds.reserve(children.size());
  for (const auto& child : children) {
    result.available_sub_guilds.push_back("[" + child.tag + "] " + child.name);
  }
  const SubGuildRow* chosen = nullptr;
  auto trimmed_query = sub_guild_query;
  while (!trimmed_query.empty() && (trimmed_query.front() == ' ' || trimmed_query.front() == '\t')) {
    trimmed_query.remove_prefix(1);
  }
  while (!trimmed_query.empty() && (trimmed_query.back() == ' ' || trimmed_query.back() == '\t')) {
    trimmed_query.remove_suffix(1);
  }
  if (!trimmed_query.empty() && trimmed_query.front() == '@') {
    trimmed_query.remove_prefix(1);
  }
  if (trimmed_query.empty()) {
    if (children.size() == 1) {
      chosen = &children[0];
    } else {
      result.error = SocialError::sub_guild_required;
      return result;
    }
  } else {
    const auto needle = lower_ascii_copy(trimmed_query);
    for (const auto& child : children) {
      if (lower_ascii_copy(child.name) == needle || lower_ascii_copy(child.tag) == needle ||
          lower_ascii_copy(child.leader_name) == needle) {
        chosen = &child;
        break;
      }
    }
    if (!chosen) {
      result.error = SocialError::sub_guild_not_found;
      return result;
    }
  }
  if (const auto sub = read_guild(db_, chosen->id)) {
    result.migrated_accounts.reserve(sub->members.size());
    for (const auto& member : sub->members) {
      result.migrated_accounts.push_back(member.account);
    }
  }
  result.target_guild_name = current->name;
  result.target_guild_tag = current->tag;
  result.source_guild_name = chosen->name;
  result.source_guild_tag = chosen->tag;
  run(db_, "DELETE FROM guild_affiliations WHERE guild_id=?1", chosen->id);
  transaction.commit();
  ++guild_revision_;
  result.committed = true;
  return result;
}

GuildSquadPolicyResult Guests::set_guild_squad_policy(const std::string& actor,
                                                      GuildSquadPolicy policy) {
  GuildSquadPolicyResult result;
  if (memory_) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  const auto current = read_guild(db_, member_guild(db_, actor));
  if (!current) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  if (current->leader != actor) {
    result.error = SocialError::must_be_leader;
    return result;
  }
  run(db_,
      "INSERT INTO guild_squad_policies(guild_id,policy) VALUES(?1,?2) "
      "ON CONFLICT(guild_id) DO UPDATE SET policy=excluded.policy",
      current->id, static_cast<int>(policy));
  transaction.commit();
  ++guild_revision_;
  result.committed = true;
  result.policy = policy;
  result.whitelist_labels = current->squad_whitelist_labels;
  return result;
}

GuildSquadPolicyResult Guests::update_guild_squad_whitelist(const std::string& actor,
                                                            std::string_view target_query,
                                                            bool add, bool clear_all) {
  GuildSquadPolicyResult result;
  if (memory_) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  const auto current = read_guild(db_, member_guild(db_, actor));
  if (!current) {
    result.error = SocialError::not_in_guild;
    return result;
  }
  if (current->leader != actor) {
    result.error = SocialError::must_be_leader;
    return result;
  }
  if (clear_all) {
    run(db_, "DELETE FROM guild_squad_whitelist WHERE guild_id=?1", current->id);
    transaction.commit();
    ++guild_revision_;
    result.committed = true;
    result.policy = current->squad_policy;
    return result;
  }
  auto q = target_query;
  while (!q.empty() && (q.front() == ' ' || q.front() == '\t')) q.remove_prefix(1);
  while (!q.empty() && (q.back() == ' ' || q.back() == '\t')) q.remove_suffix(1);
  if (!q.empty() && q.front() == '@') q.remove_prefix(1);
  if (q.size() >= 2 && q.front() == '[' && q.back() == ']') {
    q.remove_prefix(1);
    q.remove_suffix(1);
  }
  if (q.empty()) {
    result.error = SocialError::guild_not_found;
    return result;
  }
  const std::string query_str(q);
  Statement find(db_,
                 "SELECT g.id,g.name,g.tag FROM guilds g "
                 "LEFT JOIN profiles p ON p.account=g.leader "
                 "WHERE g.tag=?1 COLLATE NOCASE OR g.name=?1 COLLATE NOCASE "
                 "OR p.name=?1 COLLATE NOCASE "
                 "ORDER BY CASE WHEN g.tag=?1 COLLATE NOCASE THEN 0 "
                 "WHEN g.name=?1 COLLATE NOCASE THEN 1 ELSE 2 END, g.id LIMIT 1",
                 query_str);
  if (find.step() != SQLITE_ROW) {
    result.error = SocialError::guild_not_found;
    return result;
  }
  const auto target_id = column_text(find.value, 0);
  const auto target_name = column_text(find.value, 1);
  const auto target_tag = column_text(find.value, 2);
  if (target_id == current->id) {
    result.error = SocialError::cannot_whitelist_own_guild;
    return result;
  }
  auto next_policy = current->squad_policy;
  if (add) {
    run(db_,
        "INSERT INTO guild_squad_whitelist(guild_id,allowed_guild_id) VALUES(?1,?2) "
        "ON CONFLICT DO NOTHING",
        current->id, target_id);
    if (next_policy != GuildSquadPolicy::whitelist) {
      next_policy = GuildSquadPolicy::whitelist;
      run(db_,
          "INSERT INTO guild_squad_policies(guild_id,policy) VALUES(?1,?2) "
          "ON CONFLICT(guild_id) DO UPDATE SET policy=excluded.policy",
          current->id, static_cast<int>(next_policy));
    }
  } else {
    run(db_, "DELETE FROM guild_squad_whitelist WHERE guild_id=?1 AND allowed_guild_id=?2",
        current->id, target_id);
  }
  std::vector<std::string> labels;
  {
    Statement wl(db_,
                 "SELECT g.tag,g.name FROM guild_squad_whitelist w "
                 "JOIN guilds g ON g.id=w.allowed_guild_id "
                 "WHERE w.guild_id=?1 ORDER BY g.name COLLATE NOCASE,g.name,g.id",
                 current->id);
    while (wl.step() == SQLITE_ROW) {
      labels.push_back("[" + column_text(wl.value, 0) + "] " + column_text(wl.value, 1));
    }
  }
  transaction.commit();
  ++guild_revision_;
  result.committed = true;
  result.policy = next_policy;
  result.target_guild_name = target_name;
  result.target_guild_tag = target_tag;
  result.whitelist_labels = std::move(labels);
  return result;
}

bool Guests::guild_allows_incoming_squad(const std::string& target_account,
                                         const std::string& inviter_account) const {
  if (memory_ || target_account == inviter_account) return true;
  std::lock_guard lock(mutex_);
  Statement target_q(db_,
                     "SELECT m.guild_id,COALESCE(sp.policy,0) FROM guild_members m "
                     "LEFT JOIN guild_squad_policies sp ON sp.guild_id=m.guild_id WHERE m.account=?1",
                     target_account);
  if (target_q.step() != SQLITE_ROW) return true;
  const auto target_guild = column_text(target_q.value, 0);
  const auto policy = decode_squad_policy(sqlite3_column_int(target_q.value, 1));
  if (policy == GuildSquadPolicy::open) return true;
  const auto inviter_guild = member_guild(db_, inviter_account);
  if (!inviter_guild.empty() && inviter_guild == target_guild) return true;
  if (policy == GuildSquadPolicy::outbound_only) return false;
  if (inviter_guild.empty()) return false;
  Statement check_wl(db_,
                     "SELECT 1 FROM guild_squad_whitelist WHERE guild_id=?1 AND allowed_guild_id=?2",
                     target_guild, inviter_guild);
  return check_wl.step() == SQLITE_ROW;
}

std::vector<std::string> Guests::blocked_accounts(const std::string& actor) const {
  if (memory_) return {};
  std::lock_guard lock(mutex_);
  Statement query(db_, "SELECT target FROM blocked_accounts WHERE account=?1 ORDER BY target",
                  actor);
  std::vector<std::string> result;
  while (query.step() == SQLITE_ROW) {
    result.push_back(column_text(query.value, 0));
  }
  return result;
}

SocialResult Guests::set_blocked(const std::string& actor, const std::string& target,
                                 bool blocked) {
  if (memory_) return {false, SocialError::unknown_account};
  if (actor == target) {
    return {false, SocialError::target_self};
  }
  std::lock_guard lock(mutex_);
  Transaction transaction(db_);
  if (!social_name(db_, actor)) {
    return {false, SocialError::unknown_account};
  }
  if (!social_name(db_, target)) {
    return {false, SocialError::target_not_found};
  }
  if (blocked) {
    Statement count(db_, "SELECT count(*) FROM blocked_accounts WHERE account=?1 AND target<>?2",
                    actor, target);
    count.step();
    if (sqlite3_column_int64(count.value, 0) >=
        static_cast<std::int64_t>(limits::maximum_social_storage)) {
      return {false, SocialError::block_list_full};
    }
    run(db_,
        "INSERT INTO blocked_accounts(account,target) VALUES(?1,?2) "
        "ON CONFLICT DO NOTHING",
        actor, target);
  } else {
    run(db_, "DELETE FROM blocked_accounts WHERE account=?1 AND target=?2", actor, target);
    if (sqlite3_changes(db_) == 0) {
      return {false, SocialError::blocked_player_not_found};
    }
  }
  transaction.commit();
  return {true, {}};
}

std::size_t Guests::clear_blocks(const std::string& actor) {
  if (memory_) return 0;
  std::lock_guard lock(mutex_);
  run(db_, "DELETE FROM blocked_accounts WHERE account=?1", actor);
  return static_cast<std::size_t>(sqlite3_changes(db_));
}

}  // namespace florr::store
