// Native unit test for client/net/server_commands.hpp.

#include "server_commands.hpp"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace florr::client::net;
using florr::client::wire::encode_typed_u32;
using florr::client::wire::write_varuint;

std::size_t checks = 0;
std::size_t failures = 0;

void check(bool condition, const std::string& message) {
  ++checks;
  if (!condition) {
    ++failures;
    std::cerr << "FAIL " << message << "\n";
  }
}

void append(std::vector<std::uint8_t>& out, const std::string& text) {
  out.insert(out.end(), text.begin(), text.end());
  out.push_back(0);
}

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
  for (unsigned i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
}
void append_f32(std::vector<std::uint8_t>& out, float value) {
  std::uint32_t raw = 0;
  std::memcpy(&raw, &value, 4);
  append_u32(out, raw);
}
void append_typed(std::vector<std::uint8_t>& out, std::uint32_t value) {
  const auto encoded = encode_typed_u32(value);
  out.insert(out.end(), encoded.begin(), encoded.end());
}

}  // namespace

int main() {
  ServerCommand cmd;

  {  // identity 91
    std::vector<std::uint8_t> body = {91};
    append(body, "acct-token");
    check(decode_server_command(body, cmd), "identity decode");
    check(cmd.known && cmd.id == 91 && cmd.text == "acct-token", "identity fields");
  }
  {  // notice 78
    std::vector<std::uint8_t> body = {78};
    append(body, "hello");
    body.insert(body.end(), {1, 2, 3});
    check(decode_server_command(body, cmd), "notice decode");
    check(cmd.known && cmd.text == "hello" && cmd.red == 1 && cmd.green == 2 && cmd.blue == 3,
          "notice fields");
  }
  {  // profile 72
    std::vector<std::uint8_t> body = {72, 3, 0xaa, 0xbb, 0xcc};
    check(decode_server_command(body, cmd), "profile decode");
    check(cmd.known && cmd.length == 3 && cmd.blob.size() == 3 && cmd.blob[2] == 0xcc,
          "profile blob");
  }
  {  // pickup_notice 70
    std::vector<std::uint8_t> body = {70, 5, 2, 7};
    check(decode_server_command(body, cmd), "pickup decode");
    check(cmd.known && cmd.item_type == 5 && cmd.rarity == 2 && cmd.count == 7, "pickup fields");
  }
  {  // craft_result 45: ok=1, type 0 (no rarity), count 3, consumed 2
    std::vector<std::uint8_t> body = {45, 1, 0, 3, 2};
    check(decode_server_command(body, cmd), "craft decode");
    check(cmd.known && cmd.success && cmd.item_type == 0 && cmd.count == 3 && cmd.consumed == 2,
          "craft fields");
  }
  {  // warp_start 10 empty
    std::vector<std::uint8_t> body = {10};
    check(decode_server_command(body, cmd), "warp decode");
    check(cmd.known && cmd.id == 10, "warp fields");
  }
  {  // lightning_arc 62
    std::vector<std::uint8_t> body = {62};
    for (float value : {1.0f, 2.0f, 3.0f, 4.0f}) append_f32(body, value);
    check(decode_server_command(body, cmd), "lightning decode");
    check(cmd.known && cmd.coord_count == 4 && cmd.coords[0] == 1.0f && cmd.coords[3] == 4.0f,
          "lightning fields");
  }
  {  // hit_flash 97
    std::vector<std::uint8_t> body = {97};
    append_typed(body, 1120);
    body.push_back(9);
    check(decode_server_command(body, cmd), "hit_flash decode");
    check(cmd.known && cmd.handle == 1120 && cmd.kind == 9, "hit_flash fields");
  }
  {  // combat_number 5
    std::vector<std::uint8_t> body = {5};
    append_typed(body, 42);
    body.push_back(7);
    append_f32(body, 1.5f);
    check(decode_server_command(body, cmd), "combat_number decode");
    check(cmd.known && cmd.handle == 42 && cmd.kind == 7 && cmd.amount == 1.5f,
          "combat_number fields");
  }
  {  // passkey_challenge 96 blob
    std::vector<std::uint8_t> body = {96, 0xde, 0xad, 0xbe, 0xef};
    check(decode_server_command(body, cmd), "passkey decode");
    check(cmd.known && cmd.length == 4 && cmd.blob.size() == 4 && cmd.blob[0] == 0xde,
          "passkey blob");
  }
  {  // unknown command keeps opaque tail
    std::vector<std::uint8_t> body = {200, 1, 0x11, 0x22};
    check(decode_server_command(body, cmd), "unknown decode");
    check(!cmd.known && cmd.id == 200 && cmd.tail.size() == 2 && cmd.tail[1] == 0x22,
          "unknown tail");
  }
  {  // truncated
    std::vector<std::uint8_t> body = {91, 'a'};
    check(!decode_server_command(body, cmd), "truncated identity rejected");
  }

  std::cout << "server command test: " << checks << " checks, " << failures << " failures\n";
  return failures == 0 ? 0 : 1;
}
