// Native unit test for client/net/client_requests.hpp (exception-free, g++).

#include "client_requests.hpp"

#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace florr::client::net;

std::size_t failures = 0;
std::size_t checks = 0;

void check(bool condition, const std::string& message) {
  ++checks;
  if (!condition) {
    ++failures;
    std::cerr << "FAIL " << message << "\n";
  }
}

std::string hex(const std::vector<std::uint8_t>& bytes) {
  static const char* digits = "0123456789abcdef";
  std::string out;
  for (auto b : bytes) {
    out.push_back(digits[b >> 4]);
    out.push_back(digits[b & 0x0f]);
  }
  return out;
}

std::vector<std::uint8_t> bytes(std::initializer_list<std::uint8_t> list) {
  return std::vector<std::uint8_t>(list);
}

}  // namespace

int main() {
  // Command ids pinned from protocol/builds/52618cae.json clientCommands.
  check(requests::input == 73, "input id");
  check(requests::ready == 93, "ready id");
  check(requests::world_loaded == 53, "world_loaded id");
  check(requests::renderer_state == 68, "renderer_state id");
  check(requests::swap_equipment == 31, "swap_equipment id");
  check(requests::craft == 67, "craft id");
  check(requests::chat == 16, "chat id");
  check(requests::buy_shop_petal == 99, "buy_shop_petal id");
  check(requests::plinko == 12, "plinko id");
  check(requests::passkey_challenge == 46, "passkey_challenge id");

  // Primitive writers.
  check(requests::empty().empty(), "empty payload");
  check(hex(requests::u8(7)) == "07", "u8");
  check(hex(requests::varuint(300)) == "ac02", "varuint 300");
  check(hex(requests::varuint(0)) == "00", "varuint 0");
  check(hex(requests::f32(1.0f)) == "0000803f", "f32 1.0");
  check(hex(requests::f64(1.0)) == "000000000000f03f", "f64 1.0");
  check(hex(requests::string("abc")) == "61626300", "cstring");
  check(hex(requests::string("")) == "00", "empty cstring");
  check(hex(requests::blob(bytes({1, 2, 3}))) == "03010203", "blob");
  check(hex(requests::blob({})) == "00", "empty blob");
  {
    const auto typed = florr::client::wire::encode_typed_u32(0x12345678u);
    std::vector<std::uint8_t> expected(typed.begin(), typed.end());
    check(hex(requests::typed_i(0x12345678u)) == hex(expected), "typed I");
  }

  // descriptor: rarity byte only when type != 0.
  check(hex(requests::descriptor(0, 5)) == "00", "descriptor empty");
  check(hex(requests::descriptor(3, 2)) == "0302", "descriptor type 3 rarity 2");
  check(hex(requests::descriptor(300, 0)) == "ac0200", "descriptor varuint type");

  // renderer_state: I, B.
  {
    const auto typed = florr::client::wire::encode_typed_u32(0x12345678u);
    std::vector<std::uint8_t> expected(typed.begin(), typed.end());
    expected.push_back(7);
    check(hex(requests::renderer_state_payload(0x12345678u, 7)) == hex(expected),
          "renderer_state payload");
  }

  // swap_equipment: B, descriptor, B, descriptor.
  check(hex(requests::swap_equipment_payload(1, 0, 0, 2, 3, 4)) == "0100020304",
        "swap_equipment payload");

  // craft / absorb: varuint, varuint, descriptor.
  check(hex(requests::craft_payload(1, 300, 5, 2)) == "01ac020502", "craft payload");
  check(hex(requests::absorb_payload(1, 300, 5, 2)) == "01ac020502", "absorb payload");

  // assemble: B, varuint, varuint.
  check(hex(requests::assemble_payload(4, 1, 300)) == "0401ac02", "assemble payload");

  // select_loadout: B + 20 descriptors.
  {
    std::vector<requests::LoadoutSlot> slots(20);
    slots[0] = {0, 0};
    slots[1] = {3, 2};
    slots[19] = {300, 0};
    const auto payload = requests::select_loadout_payload(5, slots);
    check(payload.size() == 1 + 1 + 2 + 17 * 1 + 3, "select_loadout size");
    check(payload[0] == 5, "select_loadout index");
    check(payload[1] == 0, "select_loadout slot0 empty");
    check(payload[2] == 3 && payload[3] == 2, "select_loadout slot1");
    check(payload[payload.size() - 3] == 0xac && payload[payload.size() - 2] == 0x02 &&
              payload[payload.size() - 1] == 0x00,
          "select_loadout slot19");
  }

  // chat: string, varuint, string.
  check(hex(requests::chat_payload("g", 300, "hi")) == "6700ac02686900", "chat payload");

  // client_environment: B, string, string, string.
  check(hex(requests::client_environment_payload(1, "a", "b", "c")) == "01610062006300",
        "client_environment payload");

  // fingerprint: blob, B, varuint, d.
  check(hex(requests::fingerprint_payload(bytes({9, 8}), 1, 2, 0.0)) ==
            "02090801020000000000000000",
        "fingerprint payload");

  // buy_shop_petal: descriptor, varuint.
  check(hex(requests::buy_shop_petal_payload(3, 2, 300)) == "0302ac02",
        "buy_shop_petal payload");

  // plinko: varuint, descriptor.
  check(hex(requests::plinko_payload(300, 0, 0)) == "ac0200", "plinko payload");

  std::cout << "client requests test: " << checks << " checks, " << failures
            << " failures\n";
  return failures == 0 ? 0 : 1;
}
