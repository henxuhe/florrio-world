#pragma once

// C->S request command ids and payload writers, generated from
// protocol/builds/52618cae.json (clientCommands / clientPayloads).
// These payloads are wrapped into reliable requests by WorldSession
// (build_reliable_request / build_input_request / build_ready_request /
// build_world_loaded_request). Exception-free (client wasm flags).

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

#include "../wire/reliable.hpp"

namespace florr::client::net::requests {

// clientCommands ids (protocol/builds/52618cae.json).
constexpr std::uint32_t chat_command = 51;
constexpr std::uint32_t renderer_state = 68;
constexpr std::uint32_t swap_equipment = 31;
constexpr std::uint32_t craft = 67;
constexpr std::uint32_t trade = 50;
constexpr std::uint32_t oracle_craft = 58;
constexpr std::uint32_t forge = 59;
constexpr std::uint32_t assemble = 29;
constexpr std::uint32_t absorb = 66;
constexpr std::uint32_t select_loadout = 47;
constexpr std::uint32_t equip_from_inventory = 38;
constexpr std::uint32_t assign_secondary = 33;
constexpr std::uint32_t leave_run = 98;
constexpr std::uint32_t unequip_to_inventory = 85;
constexpr std::uint32_t ready = 93;
constexpr std::uint32_t initialize = 27;
constexpr std::uint32_t activate_bonus = 11;
constexpr std::uint32_t initialize_reply = 90;
constexpr std::uint32_t buy_talent = 4;
constexpr std::uint32_t client_environment = 95;
constexpr std::uint32_t renderer_scale = 87;
constexpr std::uint32_t select_map = 75;
constexpr std::uint32_t refund_talent = 41;
constexpr std::uint32_t settings = 43;
constexpr std::uint32_t input = 73;
constexpr std::uint32_t nickname = 2;
constexpr std::uint32_t exit_status = 84;
constexpr std::uint32_t fingerprint = 9;
constexpr std::uint32_t continue_after_death = 89;
constexpr std::uint32_t chat = 16;
constexpr std::uint32_t reset_talents = 56;
constexpr std::uint32_t passkey_challenge = 46;
constexpr std::uint32_t passkey_create = 1;
constexpr std::uint32_t passkey_get = 57;
constexpr std::uint32_t world_loaded = 53;
constexpr std::uint32_t guild_create = 69;
constexpr std::uint32_t guild_invite = 42;
constexpr std::uint32_t guild_transfer = 81;
constexpr std::uint32_t guild_motd = 21;
constexpr std::uint32_t squad_invite = 48;
constexpr std::uint32_t squad_leave = 22;
constexpr std::uint32_t guild_accept = 15;
constexpr std::uint32_t guild_kick = 64;
constexpr std::uint32_t guild_leave = 35;
constexpr std::uint32_t squad_accept = 54;
constexpr std::uint32_t squad_ignore = 49;
constexpr std::uint32_t buy_shop_petal = 99;
constexpr std::uint32_t lock_shop = 44;
constexpr std::uint32_t plinko = 12;

// Payload type writers.
inline std::vector<std::uint8_t> empty() { return {}; }

inline std::vector<std::uint8_t> u8(std::uint8_t value) { return {value}; }

inline std::vector<std::uint8_t> varuint(std::uint32_t value) {
  std::vector<std::uint8_t> out;
  wire::write_varuint(out, value);
  return out;
}

inline void append_f32(std::vector<std::uint8_t>& out, float value) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  for (int shift = 0; shift < 32; shift += 8) {
    out.push_back(static_cast<std::uint8_t>((bits >> shift) & 0xff));
  }
}

inline void append_f64(std::vector<std::uint8_t>& out, double value) {
  std::uint64_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  for (int shift = 0; shift < 64; shift += 8) {
    out.push_back(static_cast<std::uint8_t>((bits >> shift) & 0xff));
  }
}

inline std::vector<std::uint8_t> f32(float value) {
  std::vector<std::uint8_t> out;
  append_f32(out, value);
  return out;
}

inline std::vector<std::uint8_t> f64(double value) {
  std::vector<std::uint8_t> out;
  append_f64(out, value);
  return out;
}

inline void append_typed_i(std::vector<std::uint8_t>& out, std::uint32_t value) {
  const auto bytes = wire::encode_typed_u32(value);
  out.insert(out.end(), bytes.begin(), bytes.end());
}

inline std::vector<std::uint8_t> typed_i(std::uint32_t value) {
  std::vector<std::uint8_t> out;
  append_typed_i(out, value);
  return out;
}

inline void append_string(std::vector<std::uint8_t>& out, const std::string& text) {
  out.insert(out.end(), text.begin(), text.end());
  out.push_back(0);
}

inline std::vector<std::uint8_t> string(const std::string& text) {
  std::vector<std::uint8_t> out;
  append_string(out, text);
  return out;
}

inline void append_blob(std::vector<std::uint8_t>& out,
                        std::span<const std::uint8_t> bytes) {
  wire::write_varuint(out, static_cast<std::uint32_t>(bytes.size()));
  out.insert(out.end(), bytes.begin(), bytes.end());
}

inline std::vector<std::uint8_t> blob(std::span<const std::uint8_t> bytes) {
  std::vector<std::uint8_t> out;
  append_blob(out, bytes);
  return out;
}

// descriptor: type varuint; rarity u8 only when type != 0.
inline void append_descriptor(std::vector<std::uint8_t>& out, std::uint32_t type,
                              std::uint8_t rarity) {
  wire::write_varuint(out, type);
  if (type != 0) out.push_back(rarity);
}

inline std::vector<std::uint8_t> descriptor(std::uint32_t type, std::uint8_t rarity) {
  std::vector<std::uint8_t> out;
  append_descriptor(out, type, rarity);
  return out;
}

// Convenience payload builders for multi-field commands.

// renderer_state: I, B.
inline std::vector<std::uint8_t> renderer_state_payload(std::uint32_t handle,
                                                        std::uint8_t flag) {
  std::vector<std::uint8_t> out;
  append_typed_i(out, handle);
  out.push_back(flag);
  return out;
}

// swap_equipment: B, descriptor, B, descriptor.
inline std::vector<std::uint8_t> swap_equipment_payload(
    std::uint8_t slot_a, std::uint32_t type_a, std::uint8_t rarity_a,
    std::uint8_t slot_b, std::uint32_t type_b, std::uint8_t rarity_b) {
  std::vector<std::uint8_t> out = {slot_a};
  append_descriptor(out, type_a, rarity_a);
  out.push_back(slot_b);
  append_descriptor(out, type_b, rarity_b);
  return out;
}

// craft: varuint, varuint, descriptor.
inline std::vector<std::uint8_t> craft_payload(std::uint32_t first, std::uint32_t second,
                                               std::uint32_t type, std::uint8_t rarity) {
  std::vector<std::uint8_t> out;
  wire::write_varuint(out, first);
  wire::write_varuint(out, second);
  append_descriptor(out, type, rarity);
  return out;
}

// assemble: B, varuint, varuint.
inline std::vector<std::uint8_t> assemble_payload(std::uint8_t slot, std::uint32_t first,
                                                  std::uint32_t second) {
  std::vector<std::uint8_t> out = {slot};
  wire::write_varuint(out, first);
  wire::write_varuint(out, second);
  return out;
}

// absorb: varuint, varuint, descriptor.
inline std::vector<std::uint8_t> absorb_payload(std::uint32_t first, std::uint32_t second,
                                                std::uint32_t type, std::uint8_t rarity) {
  return craft_payload(first, second, type, rarity);
}

// select_loadout: B, 20 x descriptor.
struct LoadoutSlot {
  std::uint32_t type = 0;
  std::uint8_t rarity = 0;
};

inline std::vector<std::uint8_t> select_loadout_payload(
    std::uint8_t index, std::span<const LoadoutSlot> slots) {
  std::vector<std::uint8_t> out = {index};
  for (const auto& slot : slots) append_descriptor(out, slot.type, slot.rarity);
  return out;
}

// chat: string, varuint, string.
inline std::vector<std::uint8_t> chat_payload(const std::string& channel,
                                              std::uint32_t target,
                                              const std::string& text) {
  std::vector<std::uint8_t> out;
  append_string(out, channel);
  wire::write_varuint(out, target);
  append_string(out, text);
  return out;
}

// client_environment: B, string, string, string.
inline std::vector<std::uint8_t> client_environment_payload(std::uint8_t flag,
                                                            const std::string& first,
                                                            const std::string& second,
                                                            const std::string& third) {
  std::vector<std::uint8_t> out = {flag};
  append_string(out, first);
  append_string(out, second);
  append_string(out, third);
  return out;
}

// fingerprint: blob, B, varuint, d.
inline std::vector<std::uint8_t> fingerprint_payload(std::span<const std::uint8_t> data,
                                                     std::uint8_t flag, std::uint32_t number,
                                                     double value) {
  std::vector<std::uint8_t> out;
  append_blob(out, data);
  out.push_back(flag);
  wire::write_varuint(out, number);
  append_f64(out, value);
  return out;
}

// buy_shop_petal: descriptor, varuint.
inline std::vector<std::uint8_t> buy_shop_petal_payload(std::uint32_t type,
                                                        std::uint8_t rarity,
                                                        std::uint32_t count) {
  std::vector<std::uint8_t> out;
  append_descriptor(out, type, rarity);
  wire::write_varuint(out, count);
  return out;
}

// plinko: varuint, descriptor.
inline std::vector<std::uint8_t> plinko_payload(std::uint32_t value, std::uint32_t type,
                                                std::uint8_t rarity) {
  std::vector<std::uint8_t> out;
  wire::write_varuint(out, value);
  append_descriptor(out, type, rarity);
  return out;
}

}  // namespace florr::client::net::requests
