#include "app/performance.hpp"
#include "app/session.hpp"
#include "app/startup.hpp"
#include "app/world_router.hpp"
#include "core/activity_log.hpp"
#include "core/json.hpp"
#include "core/level_stats.hpp"
#include "store/guests.hpp"
#include "wire/codec.hpp"
#include "wire/identity.hpp"
#include "wire/projection.hpp"
#include "wire/reader.hpp"
#include "wire/reliable.hpp"
#include "wire/writer.hpp"
#include "world/garden_map.hpp"
#include "world/world_catalog.hpp"
#include "world/world_instance.hpp"
#include "world/world_limits.hpp"

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace app = florr::app;
namespace core = florr::core;
namespace store = florr::store;
namespace wire = florr::wire;
namespace world = florr::world;
namespace client_command = wire::protocol::client_command;
namespace transport = wire::protocol::transport;

void require(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

struct TempDir {
  std::filesystem::path path;
  TempDir() {
    const auto stamp = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    path = std::filesystem::temp_directory_path() / ("florrio-fixes-stress-" + stamp);
    std::filesystem::create_directories(path);
  }
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path, ec);
  }
};

std::shared_ptr<const world::WorldCatalog> shared_catalog() {
  static auto catalog = std::make_shared<const world::WorldCatalog>(
      world::WorldCatalog::load(std::filesystem::path(WORLD_SOURCE_ROOT) /
                                "data/catalog/catalog.json"));
  return catalog;
}

world::GardenMap open_map(std::string_view id) {
  return world::GardenMap::load_from_text(std::string(R"({
    "schema":"world.compiled-map/1","mapId":")") + std::string(id) + R"(",
    "source":{"sha256":"fixes-stress-map"},
    "grid":{"width":128,"height":128,"tileWidth":64},
    "bounds":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "playableRegion":{"minX":0,"minY":0,"maxX":8192,"maxY":8192},
    "spawn":[2000,2000],"collision":[],"spawnAreas":[],
    "checkpoints":[],"warps":[],"respawnAreas":[]})");
}

void exec_sql(const std::filesystem::path& db_path, const std::string& sql) {
  sqlite3* db{};
  require(sqlite3_open(db_path.string().c_str(), &db) == SQLITE_OK, "Cannot open sqlite db");
  char* err{};
  const int rc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &err);
  std::string msg = err ? err : "";
  if (err) sqlite3_free(err);
  sqlite3_close(db);
  require(rc == SQLITE_OK, "SQL failed: " + msg);
}

struct MiniClient {
  app::Session session;
  wire::Codec codec;
  std::string identity;
  std::uint32_t seq{1};

  explicit MiniClient(app::Sessions& sessions) : session(sessions) {}

  void identify(const std::string& token = "") {
    const auto hello = wire::Writer{}
                           .u8(transport::guest_hello)
                           .cstring(wire::identity_build)
                           .cstring(token)
                           .cstring(wire::identity_build)
                           .bytes;
    const auto res = session.receive(codec.encode_client(hello));
    require(!res.close && !res.frames.empty(), "identify failed");
    for (const auto& frame : res.frames) {
      const auto decoded = codec.decode_server(frame);
      if (decoded.empty() || decoded[0] != transport::server_reliable) continue;
      wire::Reader r(decoded);
      (void)r.u8();
      (void)r.varuint();
      const auto encoded = r.take(r.remaining());
      app::Bytes body(encoded.begin(), encoded.end());
      wire::transform_reliable_body(body);
      wire::Reader c(body);
      while (!c.empty()) {
        (void)c.varuint();
        const auto cmd = c.varuint();
        if (cmd == wire::protocol::server_command::identity) {
          identity = c.cstring();
          break;
        } else if (cmd == wire::protocol::server_command::profile ||
                   cmd == wire::protocol::server_command::initialize ||
                   cmd == wire::protocol::server_command::settings ||
                   cmd == wire::protocol::server_command::passkey_challenge) {
          (void)c.take(c.varuint());
        } else {
          break;
        }
      }
    }
    require(!identity.empty(), "missing identity");
  }

  app::Result send_cmd(std::uint32_t cmd, const app::Bytes& payload = {}) {
    auto body = wire::Writer{}.varuint(seq++).varuint(cmd).append(payload).bytes;
    wire::transform_reliable_body(body);
    const auto frame = wire::Writer{}
                           .u8(transport::client_reliable)
                           .varuint(0)
                           .append(body)
                           .bytes;
    return session.receive(codec.encode_client(frame));
  }

  app::Result send_chat_command(std::string_view cmd) {
    return send_cmd(client_command::chat_command, wire::Writer{}.cstring(cmd).bytes);
  }

  app::Result send_local_chat(std::string_view msg) {
    return send_cmd(client_command::chat,
                    wire::Writer{}.cstring(msg).varuint(0).cstring("").bytes);
  }

  void poll() {
    auto res = session.tick();
    for (const auto& f : res.frames) (void)codec.decode_server(f);
  }
};

void test_officer_leave_and_guild_merge(const std::filesystem::path& dir) {
  const auto db = dir / "guild.sqlite";
  store::Guests guests(db);
  world::WorldInstance garden(core::WorldInstanceId(1), open_map("garden"), 7, shared_catalog());
  app::Sessions sessions(guests, &garden);

  auto mk = [&](const std::string& name) {
    auto c = std::make_unique<MiniClient>(sessions);
    c->identify();
    require(guests.set_name(c->identity, name).committed, "set_name " + name);
    guests.record_mob_defeat(c->identity, "lvl:" + name, 1, 0,
                             static_cast<std::uint32_t>(core::level_experience_thresholds[30]));
    c->session.disconnect();
    c = std::make_unique<MiniClient>(sessions);
    c->identify(guests.account_by_name(name).value());
    return c;
  };

  auto leader_a = mk("LeaderA");
  auto officer_a = mk("OfficerA");
  auto leader_b = mk("LeaderB");
  auto officer_b = mk("OfficerB");
  auto member_b = mk("MemberB");

  require(guests.create_guild(leader_a->identity, "AlphaGuild", "AL").committed, "create A");
  require(guests.invite_guild(leader_a->identity, officer_a->identity).committed &&
              guests.accept_guild(officer_a->identity).committed,
          "join officer A");
  require(guests.set_guild_officer(leader_a->identity, officer_a->identity, true).committed,
          "promote officer A");

  // 1. Officer can leave via HTTP UI API AND via /guild-leave!
  const auto leave_ui = sessions.leave_guild_ui(officer_a->identity);
  require(leave_ui.ok && !guests.guild(officer_a->identity).has_value(),
          "Officer must be able to leave guild via leave_guild_ui");
  require(guests.invite_guild(leader_a->identity, officer_a->identity).committed &&
              guests.accept_guild(officer_a->identity).committed &&
              guests.set_guild_officer(leader_a->identity, officer_a->identity, true).committed,
          "rejoin and re-promote officer A");
  officer_a->send_local_chat("/guild-leave");
  officer_a->poll();
  require(!guests.guild(officer_a->identity).has_value(),
          "Officer must be able to leave guild via /guild-leave");
  // Leader still cannot leave while other members exist.
  require(guests.invite_guild(leader_a->identity, officer_a->identity).committed &&
              guests.accept_guild(officer_a->identity).committed,
          "rejoin member A");
  require(!sessions.leave_guild_ui(leader_a->identity).ok &&
              guests.guild(leader_a->identity).has_value(),
          "Leader must not leave non-empty guild");

  // 2. Guild Merge (/guild-merge -> /guild-merge-accept, decline, cancel)
  require(guests.create_guild(leader_b->identity, "BetaGuild", "BT").committed, "create B");
  require(guests.invite_guild(leader_b->identity, officer_b->identity).committed &&
              guests.accept_guild(officer_b->identity).committed &&
              guests.set_guild_officer(leader_b->identity, officer_b->identity, true).committed,
          "join officer B");
  require(guests.invite_guild(leader_b->identity, member_b->identity).committed &&
              guests.accept_guild(member_b->identity).committed,
          "join member B");

  // Non-leader cannot initiate merge.
  officer_b->send_local_chat("/guild-merge LeaderA");
  officer_b->poll();
  leader_a->send_local_chat("/guild-merge-accept");
  leader_a->poll();
  require(guests.guild(leader_b->identity)->members.size() == 3,
          "Non-leader must not initiate guild merge");

  // Decline flow
  leader_a->send_local_chat("/guild-merge LeaderB");
  leader_a->poll();
  leader_b->send_local_chat("/guild-merge-decline");
  leader_b->poll();
  require(guests.guild(leader_b->identity)->tag == "BT" &&
              guests.guild(leader_a->identity)->members.size() == 2,
          "Declining guild merge must leave both guilds unchanged");

  // Cancel flow
  leader_a->send_local_chat("/guild-merge LeaderB");
  leader_a->poll();
  leader_a->send_local_chat("/guild-merge-cancel");
  leader_a->poll();
  leader_b->send_local_chat("/guild-merge-accept");
  leader_b->poll();
  require(guests.guild(leader_b->identity)->tag == "BT",
          "Cancelled guild merge must not be acceptable");

  // Accept flow: BetaGuild becomes an affiliated sub-guild of AlphaGuild WITHOUT disbanding!
  leader_a->send_local_chat("/guild-merge LeaderB");
  leader_a->poll();
  leader_b->send_local_chat("/guild-merge-accept");
  leader_b->poll();
  const auto merged_a = guests.guild(leader_a->identity);
  const auto merged_b = guests.guild(leader_b->identity);
  require(merged_a && merged_b && merged_a->id != merged_b->id,
          "Accepted /guild-merge must keep BetaGuild intact as an affiliated sub-guild");
  require(merged_a->members.size() == 2 && merged_b->members.size() == 3 &&
              merged_a->roster_members().size() == 5 && merged_b->roster_members().size() == 5,
          "Own members stay isolated (2 vs 3) while combined alliance roster has all 5 members");
  require(merged_b->parent_guild_id == merged_a->id &&
              merged_b->parent_guild_name == "AlphaGuild" &&
              merged_b->parent_guild_tag == "AL" &&
              merged_a->sub_guild_names.size() == 1 &&
              merged_a->sub_guild_names[0] == "BetaGuild",
          "Parent/sub-guild metadata must reflect AlphaGuild -> BetaGuild affiliation");
  // Flower tags: Main guild keeps [MainTag] (AL); sub-guild displays [MainTag/SubTag] (AL/BT)!
  require(guests.guild_tag(leader_b->identity) == "AL/BT" &&
              guests.guild_tag(member_b->identity) == "AL/BT" &&
              merged_b->display_tag() == "AL/BT",
          "Sub-guild members must display [MainTag/SubTag] (AL/BT)");
  require(guests.guild_tag(leader_a->identity) == "AL" &&
              guests.guild_tag(officer_a->identity) == "AL" &&
              merged_a->display_tag() == "AL",
          "Main-guild members must keep [MainTag] (AL)");
  // Guild UI state: alliance total 5, own members isolated, sub-guild names formatted with (BetaGuild).
  const auto ui_a = sessions.guild_ui_state(leader_a->identity);
  const auto ui_b = sessions.guild_ui_state(leader_b->identity);
  require(ui_a.total_members == 5 && ui_a.own_members == 2 && ui_a.member_names.size() == 2 &&
              ui_b.total_members == 5 && ui_b.own_members == 3 && ui_b.member_names.size() == 3,
          "guild_ui_state must report shared alliance total and own manageable members separately");
  require(ui_b.leader_name == "LeaderB (BT)" &&
              std::ranges::find(ui_a.leader_names, "LeaderB (BT)") != ui_a.leader_names.end() &&
              std::ranges::find(ui_a.officer_names, "OfficerB (BT)") == ui_a.officer_names.end() &&
              std::ranges::find(ui_b.officer_names, "OfficerB (BT)") != ui_b.officer_names.end(),
          "Sub-guild members must show (SubGuildTag) while officer_names only exposes viewer's own guild officers");
  // Management isolation: Main leader cannot kick or demote sub-guild members, and vice versa.
  require(!guests.kick_guild(leader_a->identity, member_b->identity).committed &&
              !guests.set_guild_officer(leader_a->identity, member_b->identity, true).committed &&
              !guests.kick_guild(leader_b->identity, officer_a->identity).committed &&
              guests.set_guild_officer(leader_b->identity, member_b->identity, true).committed,
          "Leaders must manage only their own guild's members and officers");
  require(guests.set_guild_officer(leader_b->identity, member_b->identity, false).committed,
          "demote member B back");

  // Shared Guild Chat: BetaGuild member posts in Guild channel -> AlphaGuild leader receives it!
  leader_a->send_cmd(client_command::ready, {1});
  member_b->send_cmd(client_command::ready, {1});
  garden.step(0.05);
  leader_a->poll();
  member_b->poll();
  member_b->send_cmd(client_command::chat,
                     wire::Writer{}.cstring("alliance-hello").varuint(2).cstring("").bytes);
  const auto tick_a = leader_a->session.tick();
  bool got_alliance_chat = false;
  for (const auto& frame : tick_a.frames) {
    const auto decoded = leader_a->codec.decode_server(frame);
    if (decoded.empty()) continue;
    const std::string raw_direct(reinterpret_cast<const char*>(decoded.data()), decoded.size());
    if (raw_direct.find("alliance-hello") != std::string::npos) {
      got_alliance_chat = true;
      break;
    }
    if (decoded[0] == transport::server_reliable) {
      wire::Reader r(decoded);
      (void)r.u8();
      (void)r.varuint();
      const auto encoded = r.take(r.remaining());
      app::Bytes body(encoded.begin(), encoded.end());
      wire::transform_reliable_body(body);
      const std::string raw(reinterpret_cast<const char*>(body.data()), body.size());
      if (raw.find("alliance-hello") != std::string::npos) {
        got_alliance_chat = true;
        break;
      }
    }
  }
  require(got_alliance_chat, "Main guild and sub-guild must share the same Guild chat channel");

  // Leave any auto-matched squad (which also puts auto-join on a 30s cooldown) before testing
  // explicit Guild panel Squad button invites using "Name (SubGuildName)" strings.
  officer_a->send_cmd(client_command::ready, {1});
  garden.step(0.05);
  officer_a->poll();
  leader_a->send_cmd(client_command::squad_leave, {});
  officer_a->send_cmd(client_command::squad_leave, {});
  member_b->send_cmd(client_command::squad_leave, {});
  leader_a->poll();
  officer_a->poll();
  member_b->poll();
  require(sessions.reward_squad(officer_a->session.account()).empty(),
          "Pre-test squad cleared");

  // Cross-guild direct Squad invite using the Guild panel's displayed "Name (SubGuildName)" string!
  // Native client f3807 -> f1591 sends guild->member_names[idx] when clicking Squad on a member row.
  officer_a->send_cmd(client_command::squad_invite,
                      wire::Writer{}.cstring("MemberB (WrongGuild)").bytes);
  member_b->send_cmd(client_command::squad_accept, {});
  officer_a->poll();
  member_b->poll();
  require(sessions.reward_squad(officer_a->session.account()).empty(),
          "Mismatched sub-guild suffix must not resolve target");

  officer_a->send_cmd(client_command::squad_invite,
                      wire::Writer{}.cstring("MemberB (BT)").bytes);
  member_b->send_cmd(client_command::squad_accept, {});
  officer_a->poll();
  member_b->poll();
  const auto cross_squad = sessions.reward_squad(officer_a->session.account());
  require(cross_squad.size() == 2 &&
              std::ranges::find(cross_squad, officer_a->session.account()) != cross_squad.end() &&
              std::ranges::find(cross_squad, member_b->session.account()) != cross_squad.end(),
          "Main guild clicking Guild panel Squad on 'MemberB (BT)' must directly form squad");
  member_b->send_cmd(client_command::squad_leave, {});
  officer_a->poll();
  member_b->poll();
  require(sessions.reward_squad(officer_a->session.account()).empty(), "Squad dissolved cleanly");

  // Anti-nesting: BetaGuild (already sub-guild) cannot accept another sub-guild or re-merge!
  auto leader_c = mk("LeaderC");
  auto member_c = mk("MemberC");
  require(guests.create_guild(leader_c->identity, "CapGuild", "CP").committed &&
              guests.invite_guild(leader_c->identity, member_c->identity).committed &&
              guests.accept_guild(member_c->identity).committed,
          "create CapGuild");
  require(!guests.merge_guilds(leader_b->identity, leader_c->identity).committed &&
              guests.merge_guilds(leader_b->identity, leader_c->identity).error ==
                  store::SocialError::guild_already_affiliated,
          "Sub-guild cannot accept its own nested sub-guild");
  require(!guests.merge_guilds(leader_c->identity, leader_a->identity).committed &&
              guests.merge_guilds(leader_c->identity, leader_a->identity).error ==
                  store::SocialError::guild_has_affiliates,
          "Main guild with existing sub-guilds cannot become a nested sub-guild");

  // 3. Extreme shared alliance capacity edge case: 199 + 2 = 201 (>200) must reject atomically!
  // Currently alliance has 2 (Alpha) + 3 (Beta) = 5 members -> add 194 to Alpha => alliance = 199!
  for (int i = 0; i < 194; ++i) {
    const auto tok = guests.identify("").token;
    require(guests.set_name(tok, "FillMem" + std::to_string(i)).committed, "fill name");
    require(guests.invite_guild(leader_a->identity, tok).committed &&
                guests.accept_guild(tok).committed,
            "fill alliance to 199");
  }
  require(guests.guild(leader_a->identity)->roster_members().size() == 199,
          "Alliance has 199 total members");
  const auto overflow = guests.merge_guilds(leader_a->identity, leader_c->identity);
  require(!overflow.committed && overflow.error == store::SocialError::guild_full &&
              guests.guild(leader_a->identity)->roster_members().size() == 199 &&
              guests.guild(leader_c->identity)->members.size() == 2,
          "Affiliating 199 + 2 (>200) must reject atomically without mutating either guild");
  // Remove 1 member from CapGuild -> 199 + 1 = 200 succeeds!
  require(guests.leave_guild(member_c->identity).committed, "CapGuild down to 1");
  const auto exact_cap = guests.merge_guilds(leader_a->identity, leader_c->identity);
  require(exact_cap.committed && guests.guild(leader_a->identity)->roster_members().size() == 200,
          "Affiliating 199 + 1 (=200) must commit cleanly");
  require(guests.guild_tag(leader_a->identity) == "AL" &&
              guests.guild_tag(leader_b->identity) == "AL/BT" &&
              guests.guild_tag(leader_c->identity) == "AL/CP",
          "Multi-sub-guild flower tags must show AL for main guild and AL/BT, AL/CP for sub-guilds");

  // Sub-guild 1 (BetaGuild) <-> Sub-guild 2 (CapGuild) direct Squad via Guild panel display name!
  leader_c->send_cmd(client_command::ready, {1});
  garden.step(0.05);
  leader_c->poll();
  member_b->send_cmd(client_command::squad_leave, {});
  leader_c->send_cmd(client_command::squad_leave, {});
  member_b->poll();
  leader_c->poll();
  member_b->send_cmd(client_command::squad_invite,
                     wire::Writer{}.cstring("LeaderC (CP)").bytes);
  leader_c->send_cmd(client_command::squad_accept, {});
  member_b->poll();
  leader_c->poll();
  const auto sub_to_sub_squad = sessions.reward_squad(member_b->session.account());
  require(sub_to_sub_squad.size() == 2 &&
              std::ranges::find(sub_to_sub_squad, member_b->session.account()) !=
                  sub_to_sub_squad.end() &&
              std::ranges::find(sub_to_sub_squad, leader_c->session.account()) !=
                  sub_to_sub_squad.end(),
          "Sub-guild 1 clicking Guild panel Squad on Sub-guild 2 ('LeaderC (CP)') must form squad");
  leader_c->send_cmd(client_command::squad_leave, {});
  member_b->poll();
  leader_c->poll();
  // At 200 alliance total, inviting a new player into BetaGuild must ALSO be rejected as guild_full!
  const auto extra_tok = guests.identify("").token;
  require(guests.set_name(extra_tok, "ExtraGuy").committed, "extra name");
  require(guests.invite_guild(leader_b->identity, extra_tok).error == store::SocialError::guild_full,
          "Sub-guild invite must respect shared 200 alliance member cap");

  // 4. Peacefully detach via /guild-unmerge (both sub-guild leader & main guild leader)!
  // Main leader has 2 sub-guilds (BetaGuild, CapGuild) -> omitting arg requires specifying which.
  require(guests.unmerge_guild(leader_a->identity).error == store::SocialError::sub_guild_required,
          "Main leader with multiple sub-guilds must specify which sub-guild to unmerge");
  // Sub-guild leader C detaches itself via /guild-unmerge -> CapGuild restored standalone!
  leader_c->send_local_chat("/guild-unmerge");
  leader_c->poll();
  require(guests.guild(leader_c->identity)->parent_guild_id.empty() &&
              guests.guild_tag(leader_c->identity) == "CP" &&
              guests.guild(leader_a->identity)->roster_members().size() == 199,
          "Sub-guild leader /guild-unmerge must cleanly restore independent guild and tag");
  // Main leader detaches the remaining single sub-guild (BetaGuild) with no argument!
  leader_a->send_local_chat("/guild-unmerge");
  leader_a->poll();
  require(guests.guild(leader_b->identity)->parent_guild_id.empty() &&
              guests.guild_tag(leader_b->identity) == "BT" &&
              guests.guild_tag(leader_a->identity) == "AL" &&
              guests.guild(leader_b->identity)->members.size() == 3 &&
              guests.guild(leader_a->identity)->roster_members().size() == 196,
          "Main leader /guild-unmerge must cleanly detach BetaGuild and restore both tags");
}

void test_crystal_debt_repair_and_migration(const std::filesystem::path& dir) {
  const auto db = dir / "crystal.sqlite";
  std::string admin_tok, stuck_tok;
  {
    store::Guests guests(db);
    admin_tok = guests.identify("").token;
    stuck_tok = guests.identify("").token;
    require(guests.set_name(admin_tok, "AdminCrys").committed &&
                guests.set_name(stuck_tok, "StuckCrys").committed,
            "crystal names");
    exec_sql(db, "UPDATE guests SET is_admin=1 WHERE token='" + admin_tok + "'");
    // Give stuck_tok Lv.200 XP and huge crystal_debt, then downgrade to Lv.120 via admin API.
    const auto lv200_xp = core::level_experience_thresholds[199];
    const auto res_up = guests.admin_update_user(admin_tok, stuck_tok, guests.profile_version(stuck_tok),
                                                 {}, 200u);
    require(res_up.committed && guests.experience(stuck_tok) >= lv200_xp, "set lv200");
    const auto huge_debt = lv200_xp / 21;
    exec_sql(db, "INSERT INTO npc_accounts(account,crystal_debt,crystal_updated_at) VALUES('" +
                     stuck_tok + "'," + std::to_string(huge_debt) + ",1000.0)");
    // Admin downgrades user to Lv.120 -> crystal_debt must immediately clamp <= lv120_xp/21!
    const auto res_down = guests.admin_broadcast_level(
        admin_tok, store::LevelAdjustMode::set, 120.0,
        std::vector<std::string>{stuck_tok}, "downgrade test", "test", false, false, 1000.0);
    require(res_down.committed, "downgrade to lv120");
    const auto status_now = guests.npc_status(stuck_tok, 1000.0);
    const auto status_later = guests.npc_status(stuck_tok, 1000.0 + 3600.0);
    require(status_later.crystal_energy > status_now.crystal_energy + 0.01,
            "Crystal energy must immediately recharge after Lv.200 -> Lv.120 downgrade");
  }
  // Simulate pre-v51 stuck DB and reopen -> Schema v51 migration must repair it!
  exec_sql(db, "UPDATE npc_accounts SET crystal_debt=999999999999, crystal_updated_at=1000.0 "
               "WHERE account='" + stuck_tok + "';"
               "DELETE FROM schema_migrations WHERE version>=51; PRAGMA user_version=50;");
  {
    store::Guests migrated(db);
    const auto st = migrated.npc_status(stuck_tok, 1000.0 + 3600.0);
    require(st.crystal_debt <= migrated.experience(stuck_tok) / 21,
            "Schema v51 migration must clamp stuck crystal_debt <= experience/21");
    require(st.crystal_energy > 0.0,
            "Repaired pre-v51 account must have recharging crystal energy");
  }
}

void test_mound_timeout_and_drop_flood_stress() {
  // 1. Wild unentered mound auto-bursts after 300s (lifetime).
  {
    world::WorldInstance inst(core::WorldInstanceId(10), open_map("desert"), 99, shared_catalog());
    const auto mound = inst.spawn_mob_from_catalog(world::Mob::termite_mound, world::Rarity::ultra,
                                                   {2000, 2000});
    require(inst.profile(mound) != nullptr, "mound spawned");
    inst.profile(mound)->lifetime = inst.elapsed() + 300.0;
    for (int i = 0; i < 1495; ++i) inst.step(0.2);
    require(inst.profile(mound) != nullptr, "mound stays alive before 300s");
    for (int i = 0; i < 10; ++i) inst.step(0.2);
    require(inst.profile(mound) == nullptr, "unentered mound must auto-burst after 300s");
  }

  // 2. Opened mound with all occupants dead auto-bursts after 20s!
  {
    auto ext_map = open_map("jungle");
    world::WorldInstance outside(core::WorldInstanceId(11), std::move(ext_map), 101, shared_catalog());
    app::WorldRouter router(outside, shared_catalog());
    router.load_maps(std::filesystem::path(WORLD_SOURCE_ROOT) / "data/maps/index.json");
    const core::AccountId acc(42);
    const core::ConnectionId conn(42);
    outside.enqueue_loadout(acc, {});
    outside.enqueue_join(acc, conn);
    outside.step(0.05);
    router.remember(acc, outside);
    const auto mound = outside.spawn_mob_from_catalog(world::Mob::termite_mound, world::Rarity::common,
                                                      {2200, 2000});
    const auto* p = outside.players().find_account(acc);
    outside.bodies().find(p->body)->position = {2200, 2000};
    if (auto* prof = outside.profile(p->body)) prof->status.invulnerable_until = 100000;
    for (int i = 0; i < 30; ++i) {
      router.step(0.05);
      if (router.world_for(acc) != &outside) break;
    }
    auto* inside = router.world_for(acc);
    require(inside != nullptr && inside != &outside, "player entered mound");
    router.confirm_projection(acc, *inside);
    // Kill sole occupant inside mound -> 0 living occupants -> auto-bursts after 20s!
    inside->enqueue_kill(inside->players().find_account(acc)->life);
    router.step(0.05);
    require(inside->players().find_account(acc)->phase == florr::sim::PlayerPhase::dead,
            "occupant dead inside mound");
    for (int i = 0; i < 125; ++i) router.step(0.2);
    require(router.world_for(acc) == &outside && outside.profile(mound) == nullptr,
            "abandoned/all-dead mound must auto-burst within ~20s and clean up exterior entrance");
  }

  // 3. Drop-flood extreme stress test: 1 player floods 2,000+ drops while Super/Eternal/Unique stay protected!
  {
    world::WorldInstance inst(core::WorldInstanceId(12), open_map("garden"), 123, shared_catalog());
    const core::AccountId flooder(777);
    const core::ConnectionId conn(777);
    inst.enqueue_join(flooder, conn);
    inst.step(0.05);
    // Protect rare drops first
    for (int i = 0; i < 10; ++i) {
      inst.spawn_drop(world::Petal::rose, world::Rarity::super,
                      {2000.0 + i * 20.0, 2000.0}, flooder, 1);
    }
    for (int i = 0; i < 5; ++i) {
      inst.spawn_drop(world::Petal::yggdrasil, world::Rarity::eternal,
                      {2200.0 + i * 20.0, 2000.0}, flooder, 1);
    }
    // Now kill 600 mobs owned/killed by flooder at scattered positions so each spawns fresh drops!
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 600; ++i) {
      const double x = 500.0 + static_cast<double>((i * 211) % 6000);
      const double y = 500.0 + static_cast<double>((i * 317) % 6000);
      const auto mob = inst.spawn_mob_from_catalog(world::Mob::ladybug, world::Rarity::mythic, {x, y});
      if (!mob.valid()) continue;
      // Directly kill via kill_wild_mobs_in_radius with drops enabled
      inst.kill_wild_mobs_in_radius({x, y}, 50.0, true, flooder);
      if ((i % 30) == 29) inst.step(0.05);
    }
    inst.step(0.05);
    const double stress_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::uint64_t super_kept = 0, eternal_kept = 0;
    for (const auto& d : inst.drops()) {
      if (d.rarity == world::Rarity::super && d.kind == world::Petal::rose) super_kept += d.count;
      if (d.rarity == world::Rarity::eternal && d.kind == world::Petal::yggdrasil) {
        eternal_kept += d.count;
      }
    }
    require(inst.drops().size() <= world::limits::maximum_drops,
            "Total map drops must never exceed maximum_drops");
    require(inst.drops().size() <= 260,
            "Single flooder's active drop stacks must stay strictly capped near soft limit (got " +
                std::to_string(inst.drops().size()) + ")");
    require(super_kept == 10 && eternal_kept == 5,
            "Drop eviction must NEVER evict Super or Eternal drops (super=" +
                std::to_string(super_kept) + ", eternal=" + std::to_string(eternal_kept) + ")");
    // Verify WorldStepBreakdown populated accurately
    const auto& bd = inst.last_step_breakdown();
    require(bd.total_ms >= 0.0 && bd.players == 1 && bd.drops == inst.drops().size() &&
                bd.entities == inst.bodies().size(),
            "WorldStepBreakdown must report accurate timings and live entity counts");
    std::cout << "[stress] drop-flood 600 Mythic kills -> active stacks=" << inst.drops().size()
              << ", super_rose=" << super_kept << ", eternal_ygg=" << eternal_kept
              << ", elapsed=" << stress_ms << "ms\n";
  }

  // Regression: Desert packed at maximum_drops must STILL drop Eternal mob loot for ALL qualifiers
  // by batch-evicting older lower-rarity map clutter (never existing Super/Eternal drops), and
  // owner drop merges must refresh lifetime so newly merged loot cannot expire immediately.
  {
    world::WorldInstance desert(core::WorldInstanceId(16), open_map("desert"), 88, shared_catalog());
    desert.set_pickup_handler([](core::AccountId, const world::DroppedItem&) { return false; });
    std::vector<core::AccountId> participants;
    for (int i = 0; i < 40; ++i) {
      const core::AccountId acc(9000 + i);
      participants.push_back(acc);
      desert.enqueue_loadout(acc, world::Loadout{});
      desert.enqueue_join(acc, core::ConnectionId(9000 + i));
    }
    desert.step(0.05);
    // Keep players safely away from the kill point so drops stay on the ground for inspection.
    for (std::size_t i = 0; i < participants.size(); ++i) {
      const auto* rec = desert.players().find_account(participants[i]);
      if (rec) {
        if (auto* body = desert.bodies().find(rec->body)) {
          body->position = {500.0 + static_cast<double>(i) * 40.0, 500.0};
        }
      }
    }
    // Pre-existing protected Super & Eternal drops on the map.
    const core::AccountId bystander(8888);
    desert.spawn_drop(world::Petal::rose, world::Rarity::super, {1200.0, 1200.0}, bystander, 1);
    desert.spawn_drop(world::Petal::yggdrasil, world::Rarity::eternal, {1250.0, 1200.0}, bystander, 1);
    // Expiring drop owned by participant[0] right next to the kill spot to verify lifetime refresh.
    const auto expiring = desert.spawn_drop(world::Petal::iris, world::Rarity::mythic,
                                            {4020.0, 4000.0}, participants[0], 1);
    desert.profile(expiring)->lifetime = desert.elapsed() + 0.5;
    // Saturate the entire map to 100% maximum_drops with Epic/Legendary/Mythic clutter from unrelated accounts.
    const std::size_t fill_needed = world::limits::maximum_drops - desert.drops().size();
    for (std::size_t i = 0; i < fill_needed; ++i) {
      const auto rarity = (i % 3 == 0) ? world::Rarity::epic
                                       : ((i % 3 == 1) ? world::Rarity::legendary : world::Rarity::mythic);
      desert.spawn_drop(world::Petal::basic, rarity,
                        {6000.0 + static_cast<double>(i % 64) * 15.0,
                         6000.0 + static_cast<double>((i / 64) % 64) * 15.0},
                        core::AccountId(50000 + (i % 200)), 1);
    }
    require(desert.drops().size() == world::limits::maximum_drops,
            "Desert fixture must start 100% saturated at maximum_drops");

    // Spawn an Eternal Scorpion, give all 40 participants qualifying damage, and kill it!
    const auto et_mob = desert.spawn_mob_from_catalog(world::Mob::scorpion, world::Rarity::eternal,
                                                      {4000.0, 4000.0});
    require(et_mob.valid(), "Eternal Scorpion must spawn");
    auto* mob_prof = desert.profile(et_mob);
    mob_prof->armor = 0;
    mob_prof->damage = 0;
    const double per_hit = mob_prof->max_health * 0.024;
    for (std::size_t idx = 0; idx < participants.size(); ++idx) {
      const auto acc = participants[idx];
      const auto* rec = desert.players().find_account(acc);
      const auto shot = desert.spawn_entity(world::EntityKind::projectile, "et-hit", {4000.0, 4000.0},
                                            5, 1, acc, rec->life);
      desert.profile(shot)->damage = (idx + 1 == participants.size()) ? mob_prof->max_health * 0.2 : per_hit;
      desert.profile(shot)->lifetime = 1.0;
    }
    const auto t_et0 = std::chrono::steady_clock::now();
    desert.step(0.05);
    const double et_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_et0).count();
    require(!desert.profile(et_mob), "Eternal Scorpion must be defeated");

    std::set<core::AccountId> rewarded_owners;
    bool bystander_super_kept = false;
    bool bystander_eternal_kept = false;
    for (const auto& d : desert.drops()) {
      if (d.owner == bystander && d.rarity == world::Rarity::super) bystander_super_kept = true;
      if (d.owner == bystander && d.rarity == world::Rarity::eternal) bystander_eternal_kept = true;
      if (d.owner.value() >= 9000 && d.owner.value() < 9040 && d.entity != expiring) {
        rewarded_owners.insert(d.owner);
      }
    }
    require(desert.drops().size() <= world::limits::maximum_drops,
            "Map drop count must remain <= maximum_drops after Eternal defeat at cap");
    require(rewarded_owners.size() == participants.size(),
            "ALL 40 Eternal contributors must receive drops even when map was 100% saturated (got " +
                std::to_string(rewarded_owners.size()) + "/40)");
    require(bystander_super_kept && bystander_eternal_kept,
            "Map-wide eviction must NEVER evict existing Super or Eternal drops");
    if (const auto* exp_prof = desert.profile(expiring); exp_prof && exp_prof->drop_count > 1) {
      require(exp_prof->lifetime > desert.elapsed() + 30.0,
              "Merging fresh loot into an expiring stack must refresh its lifetime");
    }
    std::cout << "[regression] 40-player Eternal Scorpion at 100% map cap (" << world::limits::maximum_drops
              << ") -> all " << rewarded_owners.size() << "/40 rewarded, drops=" << desert.drops().size()
              << ", elapsed=" << et_ms << "ms\n";
  }
}

void test_native_admin_slash_commands_and_split_lock(const std::filesystem::path& dir) {
  const auto db = dir / "admin_cmd.sqlite";
  store::Guests guests(db);
  world::WorldInstance garden(core::WorldInstanceId(20), open_map("garden"), 55, shared_catalog());
  app::Sessions sessions(guests, &garden);

  core::AccountId last_kicked_acc{};
  std::uint32_t last_kicked_code{};
  app::ServerLifecycleHooks hooks;
  hooks.kick_account = [&](core::AccountId acc, std::string_view, std::uint32_t code) -> std::size_t {
    last_kicked_acc = acc;
    last_kicked_code = code;
    return 1;
  };
  sessions.set_server_lifecycle_hooks(std::move(hooks));

  MiniClient admin(sessions), normal(sessions);
  admin.identify();
  normal.identify();
  require(guests.set_name(admin.identity, "SuperAdmin").committed &&
              guests.set_name(normal.identity, "NormalUser").committed,
          "cmd names");
  exec_sql(db, "UPDATE guests SET is_admin=1 WHERE token='" + admin.identity + "'");
  admin.send_cmd(client_command::ready, {1});
  normal.send_cmd(client_command::ready, {1});
  garden.step(0.05);
  admin.poll();
  normal.poll();

  // 1. Non-admin MUST be strictly blocked from every native / admin command!
  const auto drops_before = garden.drops().size();
  normal.send_chat_command("/create-drop basic:super 10");
  normal.send_chat_command("/invulnerable");
  normal.send_chat_command("/uncollidable");
  normal.send_chat_command("/skin 9");
  normal.send_chat_command("/kill SuperAdmin");
  normal.send_chat_command("/disconnect 6 SuperAdmin");
  normal.send_chat_command("/complete-gallery");
  normal.send_chat_command("/one-of-everything super");
  normal.send_chat_command("/levelup 50");
  garden.step(0.05);
  normal.poll();
  require(garden.drops().size() == drops_before &&
              !garden.is_admin_invulnerable(normal.session.account()) &&
              !garden.is_admin_uncollidable(normal.session.account()) &&
              garden.flower_skin(normal.session.account()) == 0 &&
              !last_kicked_acc.valid() &&
              guests.mob_defeats(normal.identity).empty() &&
              guests.level(normal.identity) == 1,
          "Non-admin must be completely rejected from all native / admin commands");

  // 2. Admin executes native / commands via chat_command (51)!
  admin.send_chat_command("/create-drop basic:super 7");
  require(garden.drops().size() == drops_before + 1 &&
              garden.drops().back().rarity == world::Rarity::super &&
              garden.drops().back().count == 7,
          "/create-drop must spawn exact drop");

  admin.send_chat_command("/spawn-mob rock:super 2");
  admin.send_chat_command("/spawn-sacrifice ladybug:super");
  require(garden.admin_entity_counts().mobs >= 3,
          "/spawn-mob and /spawn-sacrifice must spawn mobs");

  admin.send_chat_command("/invulnerable");
  admin.send_chat_command("/uncollidable");
  admin.send_chat_command("/skin 14");
  require(garden.is_admin_invulnerable(admin.session.account()) &&
              garden.is_admin_uncollidable(admin.session.account()) &&
              garden.flower_skin(admin.session.account()) == 14,
          "/invulnerable, /uncollidable, /skin must apply live world state");

  admin.send_chat_command("/tap NormalUser");
  const auto* norm_rec = garden.players().find_account(normal.session.account());
  require(norm_rec && garden.profile(norm_rec->body)->health == 1.0,
          "/tap must reduce target HP to 1");

  // Poison & slow NormalUser then /dispell
  auto* norm_prof = garden.profile(norm_rec->body);
  norm_prof->status.poison_until = garden.elapsed() + 30.0;
  norm_prof->status.slow_until = garden.elapsed() + 30.0;
  norm_prof->status.slow_factor = 0.2;
  admin.send_chat_command("/dispell NormalUser");
  require(norm_prof->status.poison_until == 0.0 && norm_prof->status.slow_until == 0.0 &&
              norm_prof->health == norm_prof->max_health,
          "/dispell must clear negative statuses and heal target to full");

  admin.send_chat_command("/complete-gallery NormalUser");
  require(guests.mob_defeats(normal.identity).size() > 50,
          "/complete-gallery must populate mob_defeats");

  admin.send_chat_command("/levelup 50 NormalUser");
  require(guests.level(normal.identity) == 51, "/levelup must increase target level");

  admin.send_chat_command("/reset-crystal NormalUser");
  admin.send_chat_command("/reset-coin-delay NormalUser");
  admin.send_chat_command("/one-of-everything super NormalUser");
  require(guests.inventory(normal.identity).size() > 40,
          "/one-of-everything must grant Super petals");

  admin.send_chat_command("/change-name NormalUser RenamedGuy");
  require(guests.name(normal.identity) == "RenamedGuy",
          "/change-name must update player nickname");

  admin.send_chat_command("/kill-mobs 0 nodrops");
  require(garden.admin_entity_counts().mobs == 0, "/kill-mobs must remove wild mobs");

  admin.send_chat_command("/disconnect 6 RenamedGuy");
  require(last_kicked_acc == normal.session.account() &&
              last_kicked_code == wire::disconnect_reason::too_many_connections,
          "/disconnect must pass exact native disconnect code to kick_account");

  admin.send_chat_command("/flush");

  // 3. Soul Splitter infinite-revive prevention (WITHOUT locking the Splitter slot!):
  //    (a) Dead unsplit player equipping Soul Splitter must NOT spawn any living clone
  //        or enter a broken split state (Continue must still work cleanly).
  //    (b) Bandage fake-death (undead) unsplit player equipping Soul Splitter must NOT split.
  //    (c) When a split clone dies while another clone is alive, unequipping Soul Splitter
  //        remains ALLOWED (never locked) and keeps the surviving flower without free heal/invuln.
  //    (d) When ALL split clones die, unequipping & re-equipping Soul Splitter while dead
  //        must keep the player DEAD and spawn ZERO living clones.
  const auto splitter_id = world::client_petal(world::Petal::splitter);
  require(guests.admin_bulk_grant_user(
              admin.identity, admin.identity, std::nullopt,
              {{splitter_id, 7, 1}, {splitter_id, 8, 1}}, store::BulkGrantMode::add)
              .committed,
          "grant splitters");
  MiniClient victim(sessions);
  victim.identify();
  victim.send_cmd(client_command::ready, {1});
  garden.step(0.05);
  victim.poll();
  require(guests.admin_bulk_grant_user(
              admin.identity, victim.identity, std::nullopt,
              {{splitter_id, 7, 1}}, store::BulkGrantMode::add)
              .committed,
          "grant victim splitter");

  // (a) Kill unsplit victim, then equip Soul Splitter while dead -> NO living clone!
  const auto* victim_before = garden.players().find_account(victim.session.account());
  require(victim_before && victim_before->phase == florr::sim::PlayerPhase::alive,
          "victim alive before death test");
  garden.enqueue_kill(victim_before->life);
  garden.step(0.05);
  victim.poll();
  require(garden.players().find_account(victim.session.account())->phase ==
              florr::sim::PlayerPhase::dead,
          "victim must be dead");
  victim.send_cmd(client_command::equip_from_inventory,
                  wire::Writer{}.u8(0).varuint(splitter_id).u8(7).bytes);
  garden.step(0.05);
  victim.poll();
  garden.step(0.05);
  victim.poll();
  require(garden.split_parts(victim.session.account()).empty(),
          "Dead unsplit player equipping Soul Splitter must NOT spawn a living clone");
  require(!garden.players().find_account(
              world::split_part_account(victim.session.account(), 1)),
          "No sibling clone account may exist when equipping Splitter while dead");
  require(garden.players().find_account(victim.session.account())->phase ==
              florr::sim::PlayerPhase::dead,
          "Dead player must stay dead after equipping Soul Splitter");
  // Clicking Soul Splitter while dead must not corrupt life or break continue_after_death.
  victim.send_cmd(client_command::assign_secondary,
                  wire::Writer{}.u8(0).varuint(splitter_id).u8(7).bytes);
  victim.send_cmd(client_command::continue_after_death, {});
  garden.step(0.05);
  victim.poll();
  const auto* after_continue = garden.players().find_account(victim.session.account());
  require(!after_continue || after_continue->phase == florr::sim::PlayerPhase::departed,
          "continue_after_death must still exit death screen cleanly after equipping Splitter while dead");

  // (b) Bandage fake-death (undead, 0 HP) unsplit player equipping Soul Splitter must NOT split!
  admin.send_chat_command("/invulnerable");  // turn off admin invulnerability
  const auto* admin_rec = garden.players().find_account(admin.session.account());
  require(admin_rec && admin_rec->body.valid(), "admin body valid");
  auto* admin_prof = garden.profile(admin_rec->body);
  require(admin_prof != nullptr, "admin profile valid");
  admin_prof->health = 0;
  admin_prof->status.undead_until = garden.elapsed() + 5.0;
  admin_prof->status.undead_duration = 5.0;
  admin.send_cmd(client_command::equip_from_inventory,
                 wire::Writer{}.u8(0).varuint(splitter_id).u8(7).bytes);
  garden.step(0.05);
  admin.poll();
  require(garden.split_parts(admin.session.account()).empty(),
          "Bandage-undead player equipping Soul Splitter must NOT spawn a living clone");
  // Clear undead and restore HP -> now player is genuinely alive and splits cleanly!
  admin_prof->status.undead_until = 0;
  admin_prof->status.undead_duration = 0;
  admin_prof->health = admin_prof->max_health;
  garden.step(0.05);
  admin.poll();
  garden.step(0.05);
  admin.poll();
  const auto parts = garden.split_parts(admin.session.account());
  require(parts.size() == 2, "Living Super Soul Splitter splits into 2 parts");
  // Verify split clone did NOT receive free respawn_protection invulnerability!
  const auto* p1_rec = garden.players().find_account(parts[1]);
  require(p1_rec && garden.profile(p1_rec->body)->status.invulnerable_until <= garden.elapsed(),
          "Split clone must not receive free invulnerability");

  // (c) Kill Part 1 while Part 0 is alive -> unequipping Soul Splitter must STILL BE ALLOWED
  //     (slot is NOT locked!) and cleanly merges back into surviving Part 0 without free invuln.
  garden.enqueue_kill(p1_rec->life);
  garden.step(0.05);
  admin.poll();
  require(garden.players().find_account(parts[1])->phase == florr::sim::PlayerPhase::dead,
          "Part 1 must be dead");
  admin.send_cmd(client_command::unequip_to_inventory,
                 wire::Writer{}.u8(0).varuint(splitter_id).u8(7).bytes);
  garden.step(0.05);
  admin.poll();
  require(garden.split_parts(admin.session.account()).empty(),
          "Unequipping Soul Splitter while one clone is dead must NOT be locked");
  require(garden.players().find_account(admin.session.account())->phase ==
              florr::sim::PlayerPhase::alive,
          "Surviving Part 0 must remain alive after unequipping Soul Splitter");

  // (d) Re-split while alive, then kill ALL parts -> unequipping & re-equipping while all dead
  //     must NEVER spawn a living clone!
  admin.send_cmd(client_command::equip_from_inventory,
                 wire::Writer{}.u8(0).varuint(splitter_id).u8(7).bytes);
  garden.step(0.05);
  admin.poll();
  garden.step(0.05);
  admin.poll();
  const auto parts2 = garden.split_parts(admin.session.account());
  require(parts2.size() == 2, "Re-split while alive succeeds");
  garden.enqueue_kill(garden.players().find_account(parts2[0])->life);
  garden.enqueue_kill(garden.players().find_account(parts2[1])->life);
  garden.step(0.05);
  admin.poll();
  require(garden.players().find_account(parts2[0])->phase == florr::sim::PlayerPhase::dead &&
              garden.players().find_account(parts2[1])->phase == florr::sim::PlayerPhase::dead,
          "Both split parts dead");
  admin.send_cmd(client_command::unequip_to_inventory,
                 wire::Writer{}.u8(0).varuint(splitter_id).u8(7).bytes);
  garden.step(0.05);
  admin.poll();
  require(garden.split_parts(admin.session.account()).empty() &&
              garden.players().find_account(admin.session.account())->phase ==
                  florr::sim::PlayerPhase::dead,
          "Unsplitting when all parts are dead must keep base dead");
  admin.send_cmd(client_command::equip_from_inventory,
                 wire::Writer{}.u8(0).varuint(splitter_id).u8(7).bytes);
  garden.step(0.05);
  admin.poll();
  require(garden.split_parts(admin.session.account()).empty() &&
              garden.players().find_account(admin.session.account())->phase ==
                  florr::sim::PlayerPhase::dead,
          "Re-equipping Soul Splitter after all parts died must NOT spawn any living clone");
}

void test_activity_log_extreme_burst_stress(const std::filesystem::path& dir) {
  const auto log_dir = dir / "activity-logs";
  std::filesystem::create_directories(log_dir);
  // Plant an ancient log file older than 14 days to verify automatic retention cleanup!
  const auto old_file = log_dir / "activity-2020-01-01.jsonl";
  {
    std::ofstream f(old_file);
    f << "{\"old\":true}\n";
  }
  require(std::filesystem::exists(old_file), "old file planted");

  // Verify UA parser
  const auto ua1 = core::parse_user_agent(
      "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/120.0.0.0 Safari/537.36 Edg/120.0.0.0");
  require(ua1.browser == "Edge" && ua1.os == "Windows", "Edge/Windows UA parse");
  const auto ua2 = core::parse_user_agent(
      "Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) AppleWebKit/605.1.15 Version/17.0 Mobile/15E148 Safari/604.1");
  require(ua2.browser == "Safari" && ua2.os == "iOS", "Safari/iOS UA parse");

  const std::int64_t base_ts =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch())
          .count();
  {
    core::ActivityLog::Config cfg;
    cfg.directory = log_dir;
    cfg.retention_days = 14;
    cfg.aggregation_window_ms = 10000;
    cfg.max_queue = 131072;
    cfg.recent_limit = 500;
    core::ActivityLog log(std::move(cfg));

    // Extreme burst: 50,000 rapid craft events + 10,000 ordinary km + 10,000 ordinary pickup
    // + 30 Super/Eternal/Unique immediate events + 5 discrete events!
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 50000; ++i) {
      core::ActivityLog::Event ev;
      ev.ts_ms = base_ts + (i % 5000);  // within one 10s window
      ev.kind = core::ActivityLog::Kind::craft;
      ev.event = "craft";
      ev.account = "acc_burst_1";
      ev.name = "CraftManiac";
      ev.ip = "198.51.100.42";
      ev.ua = "Mozilla/5.0 (Windows NT 10.0) Chrome/125.0";
      ev.map = "garden";
      ev.item_type = 1;
      ev.rarity = 4;  // Legendary (< 7 -> aggregated!)
      ev.attempts = 1;
      ev.successes = (i % 10 == 0) ? 1 : 0;
      ev.consumed = 5;
      ev.produced = (i % 10 == 0) ? 1 : 0;
      log.record(std::move(ev));
    }
    for (int i = 0; i < 10000; ++i) {
      core::ActivityLog::Event km;
      km.ts_ms = base_ts + (i % 5000);
      km.kind = core::ActivityLog::Kind::km;
      km.event = "km";
      km.account = "acc_burst_1";
      km.name = "CraftManiac";
      km.ip = "198.51.100.42";
      km.map = "sewers";
      km.item_type = 12;
      km.rarity = 5;  // Mythic (< 7 -> aggregated!)
      km.count = 1;
      km.xp = 100;
      log.record(std::move(km));

      core::ActivityLog::Event pk;
      pk.ts_ms = base_ts + (i % 5000);
      pk.kind = core::ActivityLog::Kind::pickup;
      pk.event = "pickup";
      pk.account = "acc_burst_1";
      pk.name = "CraftManiac";
      pk.ip = "198.51.100.42";
      pk.map = "sewers";
      pk.item_type = 22;
      pk.rarity = 6;  // Ultra (< 7 -> aggregated!)
      pk.count = 2;
      log.record(std::move(pk));
    }
    // 30 Super+ rare events (10 craft, 10 km, 10 pickup) must NOT be aggregated!
    for (int i = 0; i < 10; ++i) {
      core::ActivityLog::Event sc;
      sc.ts_ms = base_ts + i;
      sc.kind = core::ActivityLog::Kind::craft;
      sc.event = "craft";
      sc.account = "acc_burst_1";
      sc.name = "CraftManiac";
      sc.item_type = 108;
      sc.rarity = 7;
      sc.attempts = 1;
      sc.successes = 1;
      sc.consumed = 5;
      sc.produced = 1;
      sc.force_immediate = true;
      log.record(std::move(sc));

      core::ActivityLog::Event sk;
      sk.ts_ms = base_ts + i;
      sk.kind = core::ActivityLog::Kind::km;
      sk.event = "km";
      sk.account = "acc_burst_1";
      sk.item_type = 20;
      sk.rarity = 7;
      sk.xp = 50000;
      sk.force_immediate = true;
      log.record(std::move(sk));

      core::ActivityLog::Event sp;
      sp.ts_ms = base_ts + i;
      sp.kind = core::ActivityLog::Kind::pickup;
      sp.event = "pickup";
      sp.account = "acc_burst_1";
      sp.item_type = 108;
      sp.rarity = 8;
      sp.count = 1;
      sp.force_immediate = true;
      log.record(std::move(sp));
    }
    const double enqueue_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    require(enqueue_ms < 2000.0, "70,030 activity enqueues must be fast and non-blocking");

    log.flush(true);
    const auto st = log.stats();
    require(st.dropped_events == 0, "Zero events dropped when queue capacity sufficient");
    require(st.aggregated_events == 70000,
            "All 70,000 bursty ordinary craft/km/pickup events must be aggregated");
    require(st.written_lines <= 50,
            "70,030 burst events must compress into <= 50 JSONL lines (got " +
                std::to_string(st.written_lines) + ")");
    std::cout << "[stress] activity-log 70,030 burst enqueue=" << enqueue_ms
              << "ms -> written_lines=" << st.written_lines
              << ", aggregated=" << st.aggregated_events << "\n";
  }

  // Verify old log file was pruned automatically!
  require(!std::filesystem::exists(old_file),
          "Retention cleanup must remove activity log files older than 14 days");

  // Parse every line from today's JSONL file and verify exact lossless totals!
  const auto today_file = log_dir / ("activity-" + core::format_utc8_date(base_ts) + ".jsonl");
  require(std::filesystem::exists(today_file), "Today's daily JSONL file must exist");
  std::ifstream in(today_file);
  std::string line;
  std::uint64_t total_craft_attempts = 0, total_craft_consumed = 0, total_craft_produced = 0;
  std::uint64_t total_km_kills = 0, total_km_xp = 0;
  std::uint64_t total_pickup_stacks = 0, total_pickup_count = 0;
  std::size_t super_craft_lines = 0, super_km_lines = 0, super_pickup_lines = 0, line_count = 0;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    ++line_count;
    const auto obj = core::parse_json(line);
    const auto& ev = obj.at("event").as_string();
    const auto& iso = obj.at("iso").as_string();
    require(iso.ends_with("+08:00"), "ISO timestamp must include +08:00");
    if (ev == "craft_agg") {
      require(obj.at("browser").as_string() == "Chrome" && obj.at("os").as_string() == "Windows",
              "craft_agg must preserve parsed browser & OS");
      const auto& d = obj.at("detail");
      total_craft_attempts += static_cast<std::uint64_t>(d.at("attempts").as_integer());
      total_craft_consumed += static_cast<std::uint64_t>(d.at("consumed").as_integer());
      total_craft_produced += static_cast<std::uint64_t>(d.at("produced").as_integer());
    } else if (ev == "km_agg") {
      const auto& d = obj.at("detail");
      total_km_kills += static_cast<std::uint64_t>(d.at("kills").as_integer());
      total_km_xp += static_cast<std::uint64_t>(d.at("xp").as_integer());
    } else if (ev == "pickup_agg") {
      const auto& d = obj.at("detail");
      total_pickup_stacks += static_cast<std::uint64_t>(d.at("stacks").as_integer());
      total_pickup_count += static_cast<std::uint64_t>(d.at("totalCount").as_integer());
    } else if (ev == "craft") {
      ++super_craft_lines;
    } else if (ev == "km") {
      ++super_km_lines;
    } else if (ev == "pickup") {
      ++super_pickup_lines;
    }
  }
  require(total_craft_attempts == 50000 && total_craft_consumed == 250000 &&
              total_craft_produced == 5000,
          "Aggregated craft totals must be 100% lossless");
  require(total_km_kills == 10000 && total_km_xp == 1000000,
          "Aggregated km totals must be 100% lossless");
  require(total_pickup_stacks == 10000 && total_pickup_count == 20000,
          "Aggregated pickup totals must be 100% lossless");
  require(super_craft_lines == 10 && super_km_lines == 10 && super_pickup_lines == 10,
          "All 30 Super/Eternal/Unique events must be logged individually");
  std::cout << "[stress] activity-log 70,030 burst events -> " << line_count
            << " JSONL lines on disk (100% lossless totals, 14-day retention pruned)\n";
}

void test_performance_record_diagnostics() {
  app::PhaseSummary phases;
  phases.active_mounds = 3;
  phases.map_diagnostics.push_back(
      {"sewers", 1.2, 3.4, 15.6, 0.8, 4.1, 1.5, 0.4, 27.0, 12, 420, 88, 15, 700});
  app::OverBudgetSpike spike;
  spike.ts_ms = 1798646400000LL;
  spike.trigger = "cycle";
  spike.cycle_ms = 68.5;
  spike.tick_ms = 41.2;
  spike.publish_ms = 24.3;
  spike.slowest_map = "sewers";
  spike.slowest_map_ms = 32.1;
  spike.slowest_map_phase = "mobs";
  spike.slowest_map_phase_ms = 18.4;
  spike.active_mounds = 3;
  phases.recent_spikes.push_back(spike);

  const auto json_str = app::performance_record({}, {}, {}, {}, phases);
  const auto parsed = core::parse_json(json_str);
  require(parsed.at("pipeline").at("activeMounds").as_integer() == 3, "activeMounds serialized");
  require(parsed.at("mapDiagnostics").items().size() == 1 &&
              parsed.at("mapDiagnostics").items()[0].at("map").as_string() == "sewers",
          "mapDiagnostics serialized");
  require(parsed.at("recentSpikes").items().size() == 1 &&
              parsed.at("recentSpikes").items()[0].at("slowestMapPhase").as_string() == "mobs",
          "recentSpikes serialized");
}

void test_guild_sort_kick_bits_squad_policy_and_alliance_notices(
    const std::filesystem::path& tmp_dir) {
  store::Guests guests(tmp_dir / "guild_policy.sqlite");
  world::WorldInstance garden(core::WorldInstanceId(2), open_map("garden"), 11, shared_catalog());
  app::Sessions sessions(guests, &garden);

  const auto mk = [&](const std::string& name) {
    auto c = std::make_unique<MiniClient>(sessions);
    c->identify();
    require(guests.set_name(c->identity, name).committed, "set_name " + name);
    guests.record_mob_defeat(c->identity, "lvl:" + name, 1, 0,
                             static_cast<std::uint32_t>(core::level_experience_thresholds[30]));
    c->session.disconnect();
    c = std::make_unique<MiniClient>(sessions);
    c->identify(guests.account_by_name(name).value());
    c->send_cmd(client_command::ready, {1});
    return c;
  };
  auto leader_a = mk("LeaderA");
  auto officer_a = mk("OfficerA");
  auto member_a = mk("MemberA");
  auto leader_b = mk("LeaderB");
  auto officer_b = mk("OfficerB");
  auto member_b = mk("MemberB");
  auto leader_c = mk("LeaderC");
  garden.step(0.05);

  require(guests.create_guild(leader_a->identity, "AlphaGuild", "AL").committed &&
              guests.invite_guild(leader_a->identity, officer_a->identity).committed &&
              guests.accept_guild(officer_a->identity).committed &&
              guests.set_guild_officer(leader_a->identity, officer_a->identity, true).committed &&
              guests.invite_guild(leader_a->identity, member_a->identity).committed &&
              guests.accept_guild(member_a->identity).committed,
          "setup AlphaGuild");
  require(guests.create_guild(leader_b->identity, "BetaGuild", "BT").committed &&
              guests.invite_guild(leader_b->identity, officer_b->identity).committed &&
              guests.accept_guild(officer_b->identity).committed &&
              guests.set_guild_officer(leader_b->identity, officer_b->identity, true).committed &&
              guests.invite_guild(leader_b->identity, member_b->identity).committed &&
              guests.accept_guild(member_b->identity).committed,
          "setup BetaGuild");
  require(guests.create_guild(leader_c->identity, "GammaGuild", "GM").committed,
          "setup GammaGuild");
  require(guests.merge_guilds(leader_a->identity, leader_b->identity).committed,
          "affiliate BetaGuild under AlphaGuild");

  // 1. Roster sort & kick/squad flag bits directly decoded from native wire social_guild_delta!
  const auto ui_a = sessions.guild_ui_state(leader_a->identity);
  const auto ui_b = sessions.guild_ui_state(leader_b->identity);
  require(ui_a.total_members == 6 && ui_b.total_members == 6, "6 alliance members");

  struct GuildRow {
    std::string name;
    std::uint8_t flags{};
  };
  const auto decode_guild_projection = [](MiniClient& client) {
    std::vector<GuildRow> rows;
    const auto parse_frame = [&](const app::Bytes& decoded) {
      if (decoded.empty() || decoded[0] != transport::world_snapshot) return;
      wire::Reader r(decoded);
      (void)r.u8();
      (void)r.varuint();
      (void)r.varuint();
      (void)r.varuint();
      const auto payload = r.take(r.varuint());
      // Locate social_guild_delta: field 72 (guild_member_names) starts with
      // varuint(72 ^ xor_mask) followed by varuint(1 ^ xor_mask) + "LeaderA\0".
      const auto prefix = wire::Writer{}
                              .varuint(wire::protocol::entity_field::guild_member_names ^
                                       wire::protocol::tags::xor_mask)
                              .varuint(1 ^ wire::protocol::tags::xor_mask)
                              .cstring("LeaderA")
                              .bytes;
      const auto it = std::search(payload.begin(), payload.end(), prefix.begin(), prefix.end());
      if (it == payload.end()) return;
      wire::Reader gr(payload.subspan(static_cast<std::size_t>(it - payload.begin())));
      // Field 72: guild_member_names (100 indexed strings)
      (void)gr.varuint();
      std::vector<std::string> names;
      while (gr.varuint() != wire::protocol::tags::end) names.push_back(gr.cstring());
      // Field 73 (delta 1): guild_member_ids (100 indexed u32)
      require((gr.varuint() ^ wire::protocol::tags::xor_mask) == 1, "expected guild_member_ids");
      while (gr.varuint() != wire::protocol::tags::end) (void)gr.u32();
      // Field 74 (delta 1): guild_name (cstring)
      require((gr.varuint() ^ wire::protocol::tags::xor_mask) == 1, "expected guild_name");
      (void)gr.cstring();
      // Field 75 (delta 1): guild_member_flags (100 indexed u8)
      require((gr.varuint() ^ wire::protocol::tags::xor_mask) == 1, "expected guild_member_flags");
      std::vector<std::uint8_t> flags;
      while (gr.varuint() != wire::protocol::tags::end) flags.push_back(gr.u8());
      rows.clear();
      for (std::size_t i = 0; i < names.size() && i < flags.size(); ++i) {
        if (!names[i].empty()) rows.push_back({names[i], flags[i]});
      }
    };
    const auto res = client.session.tick();
    for (const auto& frame : res.frames) parse_frame(client.codec.decode_server(frame));
    return rows;
  };

  // Clear auto-squad so squad buttons (bit 32) appear cleanly.
  for (auto* c : {leader_a.get(), officer_a.get(), member_a.get(), leader_b.get(),
                  officer_b.get(), member_b.get(), leader_c.get()}) {
    c->send_cmd(client_command::squad_leave, {});
  }
  garden.step(0.05);

  const auto rows_a = decode_guild_projection(*leader_a);
  const auto rows_off_a = decode_guild_projection(*officer_a);
  const auto rows_b = decode_guild_projection(*leader_b);
  require(rows_a.size() == 6 && rows_off_a.size() == 6 && rows_b.size() == 6,
          "All 6 rows projected");
  // For AlphaGuild viewer: LeaderA, LeaderB (BT), OfficerA (own officer),
  // then alphabetical: MemberA, MemberB (BT), OfficerB (BT)!
  require(rows_a[0].name == "LeaderA" && rows_a[1].name == "LeaderB (BT)" &&
              rows_a[2].name == "OfficerA" && rows_a[3].name == "MemberA" &&
              rows_a[4].name == "MemberB (BT)" && rows_a[5].name == "OfficerB (BT)",
          "AlphaGuild roster must place own officer above members and sort Beta officer with members");
  // For BetaGuild viewer: LeaderA, LeaderB (BT), OfficerB (BT) (own officer!),
  // then alphabetical: MemberA, MemberB (BT), OfficerA!
  require(rows_b[0].name == "LeaderA" && rows_b[1].name == "LeaderB (BT)" &&
              rows_b[2].name == "OfficerB (BT)" && rows_b[3].name == "MemberA" &&
              rows_b[4].name == "MemberB (BT)" && rows_b[5].name == "OfficerA",
          "BetaGuild roster must place Beta officer above members and sort Alpha officer with members");

  // Only viewer's own guild officers show the officer badge (bits 2 & 8) and appear in officer_names;
  // other guilds' officers must NOT show an officer badge, while all guild leaders keep bit 2.
  require((rows_a[0].flags & 2) != 0 && (rows_a[0].flags & 8) == 0 &&
              (rows_a[1].flags & 2) != 0 && (rows_a[1].flags & 8) == 0 &&
              (rows_a[2].flags & 2) != 0 && (rows_a[2].flags & 8) != 0 &&
              (rows_a[5].flags & 2) == 0 && (rows_a[5].flags & 8) == 0,
          "AlphaGuild viewer must see officer badge only on own OfficerA, not Beta OfficerB");
  require((rows_b[0].flags & 2) != 0 && (rows_b[0].flags & 8) == 0 &&
              (rows_b[1].flags & 2) != 0 && (rows_b[1].flags & 8) == 0 &&
              (rows_b[2].flags & 2) != 0 && (rows_b[2].flags & 8) != 0 &&
              (rows_b[5].flags & 2) == 0 && (rows_b[5].flags & 8) == 0,
          "BetaGuild viewer must see officer badge only on own OfficerB, not Alpha OfficerA");
  const auto guild_ui_a = sessions.guild_ui_state(leader_a->identity);
  const auto guild_ui_b = sessions.guild_ui_state(leader_b->identity);
  require(guild_ui_a.officer_names.size() == 1 && guild_ui_a.officer_names[0] == "OfficerA" &&
              guild_ui_b.officer_names.size() == 1 && guild_ui_b.officer_names[0] == "OfficerB (BT)",
          "guild_ui_state.officer_names must include only viewer's own guild officers");

  // 2. Kick disable bit 64 (0x40):
  // LeaderA can kick ONLY OfficerA (row 2) and MemberA (row 3); self & Beta rows have bit 64 set!
  require((rows_a[0].flags & 64) != 0 && (rows_a[1].flags & 64) != 0 &&
              (rows_a[2].flags & 64) == 0 && (rows_a[3].flags & 64) == 0 &&
              (rows_a[4].flags & 64) != 0 && (rows_a[5].flags & 64) != 0,
          "LeaderA kick bit 64 must allow only own OfficerA/MemberA and disable self/Beta rows");
  // OfficerA can kick ONLY MemberA (row 3); LeaderA, OfficerA (self), and Beta rows have bit 64 set!
  require((rows_off_a[0].flags & 64) != 0 && (rows_off_a[1].flags & 64) != 0 &&
              (rows_off_a[2].flags & 64) != 0 && (rows_off_a[3].flags & 64) == 0 &&
              (rows_off_a[4].flags & 64) != 0 && (rows_off_a[5].flags & 64) != 0,
          "OfficerA kick bit 64 must allow only own regular MemberA");

  // 3. One-way & Whitelist cross-guild Squad policy:
  // Default open: Beta viewer sees Squad button (bit 32) on Alpha rows.
  require((rows_b[0].flags & 32) != 0 && (rows_b[5].flags & 32) != 0,
          "Open policy must show Squad button (bit 32) on Alpha rows for Beta viewer");
  leader_a->send_local_chat("/guild-squad only");
  leader_a->poll();
  require(guests.guild(leader_a->identity)->squad_policy == store::GuildSquadPolicy::outbound_only,
          "/guild-squad only must persist outbound_only in SQLite");
  // Beta viewer must NO LONGER see bit 32 on Alpha rows!
  const auto rows_b_only = decode_guild_projection(*leader_b);
  require(rows_b_only.size() == 6 && (rows_b_only[0].flags & 32) == 0 &&
              (rows_b_only[3].flags & 32) == 0 && (rows_b_only[5].flags & 32) == 0 &&
              (rows_b_only[2].flags & 32) != 0,
          "outbound_only must hide Squad bit 32 on Alpha rows for Beta viewer while keeping Beta rows squadable");
  // Beta -> Alpha invite MUST be rejected!
  member_b->send_cmd(client_command::squad_invite, wire::Writer{}.cstring("OfficerA").bytes);
  officer_a->send_cmd(client_command::squad_accept, {});
  member_b->poll();
  officer_a->poll();
  require(sessions.reward_squad(officer_a->session.account()).empty(),
          "Beta must be blocked from inviting Alpha when Alpha is outbound_only");
  // Alpha -> Beta outbound invite MUST STILL SUCCEED!
  officer_a->send_cmd(client_command::squad_invite, wire::Writer{}.cstring("MemberB (BT)").bytes);
  member_b->send_cmd(client_command::squad_accept, {});
  officer_a->poll();
  member_b->poll();
  require(sessions.reward_squad(officer_a->session.account()).size() == 2,
          "Alpha outbound invite to Beta must still succeed under outbound_only");
  member_b->send_cmd(client_command::squad_leave, {});
  officer_a->poll();
  member_b->poll();

  // Whitelist mode: allow BT, block GM!
  leader_a->send_local_chat("/guild-squad allow BT");
  leader_a->poll();
  require(guests.guild(leader_a->identity)->squad_policy == store::GuildSquadPolicy::whitelist &&
              guests.guild_allows_incoming_squad(officer_a->identity, member_b->identity) &&
              !guests.guild_allows_incoming_squad(officer_a->identity, leader_c->identity),
          "Whitelist must allow BT and block non-whitelisted GM");
  const auto rows_b_wl = decode_guild_projection(*leader_b);
  require(rows_b_wl.size() == 6 && (rows_b_wl[0].flags & 32) != 0 &&
              (rows_b_wl[5].flags & 32) != 0,
          "Whitelisted Beta viewer must see Squad bit 32 on Alpha rows again");
  // Beta can now invite Alpha!
  member_b->send_cmd(client_command::squad_invite, wire::Writer{}.cstring("OfficerA").bytes);
  officer_a->send_cmd(client_command::squad_accept, {});
  member_b->poll();
  officer_a->poll();
  require(sessions.reward_squad(officer_a->session.account()).size() == 2,
          "Whitelisted Beta must be allowed to invite Alpha");
  member_b->send_cmd(client_command::squad_leave, {});
  officer_a->poll();
  member_b->poll();
  // Gamma (not whitelisted) is rejected!
  leader_c->send_cmd(client_command::squad_invite, wire::Writer{}.cstring("OfficerA").bytes);
  officer_a->send_cmd(client_command::squad_accept, {});
  leader_c->poll();
  officer_a->poll();
  require(sessions.reward_squad(officer_a->session.account()).empty(),
          "Non-whitelisted Gamma must be blocked from inviting Alpha");
  // Remove BT from whitelist -> Beta blocked again.
  leader_a->send_local_chat("/guild-squad remove BT");
  leader_a->poll();
  require(!guests.guild_allows_incoming_squad(officer_a->identity, member_b->identity),
          "Removing BT from whitelist must block Beta again");

  // 3b. Blacklist & Main-Guild Batch Configuration across sub-guilds (exact alliance scenario):
  // Affiliate sub-guild IX (LeaderIX, MemberIX) under AlphaGuild alongside BetaGuild.
  auto leader_ix = mk("LeaderIX");
  auto member_ix = mk("MemberIX");
  auto solo_player = mk("SoloGuildless");
  garden.step(0.05);
  require(guests.create_guild(leader_ix->identity, "IxGuild", "IX").committed &&
              guests.invite_guild(leader_ix->identity, member_ix->identity).committed &&
              guests.accept_guild(member_ix->identity).committed &&
              guests.merge_guilds(leader_a->identity, leader_ix->identity).committed,
          "setup & affiliate IX sub-guild under AlphaGuild");

  // Sub-guild leader cannot batch-manage alliance!
  leader_b->send_local_chat("/guild-squad all block GM");
  leader_b->poll();
  require(guests.guild(leader_a->identity)->squad_policy == store::GuildSquadPolicy::whitelist,
          "Sub-guild leader must not be able to batch-modify main guild squad policy");

  // Main guild leader runs `/guild-squad all block IX`: updates Alpha & Beta to blacklist IX, auto-skips IX!
  leader_a->send_local_chat("/guild-squad all block IX");
  leader_a->poll();
  leader_b->poll();
  require(guests.guild(leader_a->identity)->squad_policy == store::GuildSquadPolicy::blacklist &&
              guests.guild(leader_b->identity)->squad_policy == store::GuildSquadPolicy::blacklist &&
              guests.guild(leader_ix->identity)->squad_policy == store::GuildSquadPolicy::open,
          "/guild-squad all block IX must set Alpha & Beta to blacklist while skipping IX itself");
  require(!guests.guild_allows_incoming_squad(officer_a->identity, member_ix->identity) &&
              !guests.guild_allows_incoming_squad(member_b->identity, member_ix->identity) &&
              guests.guild_allows_incoming_squad(officer_a->identity, member_b->identity) &&
              guests.guild_allows_incoming_squad(officer_a->identity, leader_c->identity) &&
              guests.guild_allows_incoming_squad(officer_a->identity, solo_player->identity) &&
              guests.guild_allows_incoming_squad(member_ix->identity, officer_a->identity),
          "Blacklist IX must block IX -> Alpha/Beta while allowing Beta/Gamma/Solo -> Alpha and Alpha -> IX");
  // Verify Guild panel Squad button (bit 32) for IX viewer: hidden on Alpha & Beta rows, shown on own IX row!
  const auto rows_ix_bl = decode_guild_projection(*leader_ix);
  bool saw_alpha_blocked = false, saw_beta_blocked = false, saw_own_ix_allowed = false;
  for (const auto& row : rows_ix_bl) {
    if (row.name == "OfficerA") {
      require((row.flags & 32) == 0, "IX viewer must NOT see Squad bit 32 on Alpha row");
      saw_alpha_blocked = true;
    } else if (row.name == "MemberB (BT)") {
      require((row.flags & 32) == 0, "IX viewer must NOT see Squad bit 32 on Beta row");
      saw_beta_blocked = true;
    } else if (row.name == "MemberIX (IX)") {
      require((row.flags & 32) != 0, "IX viewer must STILL see Squad bit 32 on own IX row");
      saw_own_ix_allowed = true;
    }
  }
  require(saw_alpha_blocked && saw_beta_blocked && saw_own_ix_allowed,
          "IX Guild panel projection must verify Alpha/Beta blocked and own IX allowed");
  // IX -> Beta squad invite must be rejected!
  member_ix->send_cmd(client_command::squad_invite, wire::Writer{}.cstring("MemberB (BT)").bytes);
  member_b->send_cmd(client_command::squad_accept, {});
  member_ix->poll();
  member_b->poll();
  require(sessions.reward_squad(member_b->session.account()).empty(),
          "IX must be rejected when inviting Beta after /guild-squad all block IX");
  // Beta -> Alpha squad invite must succeed under blacklist IX!
  member_b->send_cmd(client_command::squad_invite, wire::Writer{}.cstring("OfficerA").bytes);
  officer_a->send_cmd(client_command::squad_accept, {});
  member_b->poll();
  officer_a->poll();
  require(sessions.reward_squad(officer_a->session.account()).size() == 2,
          "Beta must still be allowed to invite Alpha when only IX is blacklisted");
  member_b->send_cmd(client_command::squad_leave, {});
  officer_a->poll();
  member_b->poll();
  // Selective sub-guild update & unblock across alliance.
  leader_a->send_local_chat("/guild-squad for BT only");
  leader_a->poll();
  require(guests.guild(leader_b->identity)->squad_policy == store::GuildSquadPolicy::outbound_only &&
              guests.guild(leader_a->identity)->squad_policy == store::GuildSquadPolicy::blacklist,
          "/guild-squad for BT only must update only Beta without changing Alpha");
  leader_a->send_local_chat("/guild-squad all unblock IX");
  leader_a->poll();
  require(guests.guild_allows_incoming_squad(officer_a->identity, member_ix->identity),
          "/guild-squad all unblock IX must remove IX from Alpha's blacklist");
  leader_a->send_local_chat("/guild-squad all open");
  leader_a->poll();
  require(guests.guild(leader_a->identity)->squad_policy == store::GuildSquadPolicy::open &&
              guests.guild(leader_b->identity)->squad_policy == store::GuildSquadPolicy::open,
          "/guild-squad all open must reset all alliance guilds back to open");

  // 4. Alliance-wide join & leave notices: new member joins Alpha -> LeaderB in Beta receives notice!
  auto joiner = mk("JoinerAlpha");
  garden.step(0.05);
  leader_b->poll();
  leader_a->send_cmd(client_command::guild_invite, wire::Writer{}.cstring("JoinerAlpha").bytes);
  leader_a->poll();
  joiner->send_cmd(client_command::guild_accept, {});
  joiner->poll();
  auto has_notice = [](MiniClient& client, std::string_view needle) {
    const auto res = client.session.tick();
    for (const auto& frame : res.frames) {
      const auto decoded = client.codec.decode_server(frame);
      if (decoded.empty()) continue;
      if (std::string_view(reinterpret_cast<const char*>(decoded.data()), decoded.size())
              .find(needle) != std::string_view::npos) {
        return true;
      }
      if (decoded[0] == transport::server_reliable) {
        wire::Reader r(decoded);
        (void)r.u8();
        (void)r.varuint();
        const auto enc = r.take(r.remaining());
        app::Bytes body(enc.begin(), enc.end());
        wire::transform_reliable_body(body);
        if (std::string_view(reinterpret_cast<const char*>(body.data()), body.size())
                .find(needle) != std::string_view::npos) {
          return true;
        }
      }
    }
    return false;
  };
  require(has_notice(*leader_b, "JoinerAlpha"),
          "Affiliated sub-guild LeaderB must receive join notice when JoinerAlpha joins AlphaGuild");
  joiner->send_cmd(client_command::guild_leave, {});
  joiner->poll();
  require(has_notice(*leader_b, "JoinerAlpha"),
          "Affiliated sub-guild LeaderB must receive leave notice when JoinerAlpha leaves AlphaGuild");
}

void test_activity_log_equipment_talents_and_world_perf(const std::filesystem::path& tmp_dir) {
  // 1. Verify equipment_agg & talents_agg coalesce high-frequency swaps cleanly & omit raw ua on *_agg.
  const auto log_dir = tmp_dir / "activity-eq-tal";
  const std::int64_t base_ts = 1798689600000LL;
  {
    core::ActivityLog::Config cfg;
    cfg.directory = log_dir;
    cfg.aggregation_window_ms = 60000;
    core::ActivityLog log(cfg);
    for (int i = 0; i < 500; ++i) {
      core::ActivityLog::Event e;
      e.ts_ms = base_ts + i;
      e.kind = core::ActivityLog::Kind::equipment;
      e.event = "equipment";
      e.account = "acc_swapper";
      e.name = "Swapper";
      e.ip = "198.51.100.7";
      e.ua = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/131.0.0.0";
      e.map = "ocean";
      e.detail_json = "{\"slots\":" + std::to_string((i % 10) + 1) + "}";
      log.record(std::move(e));
    }
    for (int i = 0; i < 200; ++i) {
      core::ActivityLog::Event e;
      e.ts_ms = base_ts + i;
      e.kind = core::ActivityLog::Kind::talents;
      e.event = "talents";
      e.account = "acc_swapper";
      e.name = "Swapper";
      e.ip = "198.51.100.7";
      e.ua = "Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/131.0.0.0";
      e.map = "ocean";
      e.detail_json = "{\"spent\":" + std::to_string(i + 1) + "}";
      log.record(std::move(e));
    }
    log.flush(true);
    const auto st = log.stats();
    require(st.aggregated_events == 700 && st.written_lines <= 4,
            "700 equipment/talents events must coalesce into <= 4 lines");
  }
  const auto log_file = log_dir / ("activity-" + core::format_utc8_date(base_ts) + ".jsonl");
  std::ifstream in(log_file);
  std::string line;
  std::uint64_t eq_changes = 0, tal_changes = 0;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    const auto obj = core::parse_json(line);
    const auto& ev = obj.at("event").as_string();
    if (ev == "equipment_agg") {
      require(!obj.find("ua"), "equipment_agg must omit redundant raw ua string");
      require(obj.at("browser").as_string() == "Chrome" && obj.at("os").as_string() == "Windows",
              "equipment_agg must preserve parsed browser/os");
      eq_changes += static_cast<std::uint64_t>(obj.at("detail").at("changes").as_integer());
    } else if (ev == "talents_agg") {
      require(!obj.find("ua"), "talents_agg must omit redundant raw ua string");
      tal_changes += static_cast<std::uint64_t>(obj.at("detail").at("changes").as_integer());
    }
  }
  require(eq_changes == 500 && tal_changes == 200,
          "equipment_agg and talents_agg must preserve exact lossless change counts");

  // 2. Ocean projectile/ground-petal tracking + 4,000-drop merge benchmark.
  world::WorldInstance ocean(core::WorldInstanceId(3), open_map("ocean"), 2026, shared_catalog());
  const auto origin = ocean.spawn_point();
  const auto t0 = std::chrono::steady_clock::now();
  for (int i = 0; i < 4000; ++i) {
    ocean.spawn_drop(world::Petal::basic, world::Rarity::common,
                     origin + core::Vec2{static_cast<double>((i % 40) * 6 - 120),
                                         static_cast<double>(((i / 40) % 40) * 6 - 120)},
                     static_cast<core::AccountId>(100 + (i % 16)), 1);
  }
  for (int step = 0; step < 10; ++step) {
    ocean.step(0.055);
  }
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::cout << "[perf] 4,000 drops + 10 ocean ticks completed in " << elapsed_ms << "ms\n";
  require(elapsed_ms < 5000.0, "4,000 drop spawn + 10 ticks must stay fast");
}

}  // namespace

int main() {
  try {
    TempDir tmp;
    test_officer_leave_and_guild_merge(tmp.path);
    test_guild_sort_kick_bits_squad_policy_and_alliance_notices(tmp.path);
    test_crystal_debt_repair_and_migration(tmp.path);
    test_mound_timeout_and_drop_flood_stress();
    test_native_admin_slash_commands_and_split_lock(tmp.path);
    test_activity_log_extreme_burst_stress(tmp.path);
    test_activity_log_equipment_talents_and_world_perf(tmp.path);
    test_performance_record_diagnostics();
    std::cout << "All fixes, guild merge, native admin commands, drop-flood stress, "
                 "70k activity-log burst stress, and performance diagnostics passed!\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "FAIL: " << error.what() << '\n';
    return 1;
  }
}
