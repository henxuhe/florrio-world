// Native unit test for client/wire/reliable.hpp (exception-free, g++).

#include "reliable.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace florr::client::wire;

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

}  // namespace

int main() {
  // Key literal: 256 bytes, first 8 and last byte pinned from transport.md.
  check(reliable_key.size() == 256, "key size");
  check(reliable_key[0] == 0x69 && reliable_key[1] == 0x83 && reliable_key[2] == 0xba &&
            reliable_key[3] == 0xcf && reliable_key[4] == 0x0d && reliable_key[5] == 0xcd &&
            reliable_key[6] == 0x1b && reliable_key[7] == 0xef,
        "key prefix 6983bacf0dcd1bef");
  check(reliable_key[255] == 0x7b, "key last byte 7b");

  // Body XOR starts at body index 0 and wraps at 256.
  {
    std::vector<std::uint8_t> zeros(5, 0);
    transform_reliable_body(zeros);
    check(hex(zeros) == "6983bacf0d", "xor zeros = key prefix");
    std::vector<std::uint8_t> again = zeros;
    transform_reliable_body(again);
    check(hex(again) == "0000000000", "xor is involutive");
    std::vector<std::uint8_t> long_body(257, 0);
    transform_reliable_body(long_body);
    check(long_body[256] == reliable_key[0], "xor wraps at 256");
  }

  // typed I: ROTL32(value, 17), little-endian.
  {
    const auto encoded = encode_typed_u32(5);
    check(encoded[0] == 0x00 && encoded[1] == 0x00 && encoded[2] == 0x0a && encoded[3] == 0x00,
          "typed 5 -> 00000a00");
    std::uint32_t decoded = 0;
    check(decode_typed_u32(encoded, decoded) && decoded == 5, "typed roundtrip 5");
    for (std::uint32_t value : {0u, 1u, 1120u, 0x12345678u, 0xffffffffu, 0x80000000u}) {
      const auto bytes = encode_typed_u32(value);
      std::uint32_t back = 0;
      check(decode_typed_u32(bytes, back) && back == value, "typed roundtrip " + std::to_string(value));
    }
    std::uint32_t ignored = 0;
    check(!decode_typed_u32(std::array<std::uint8_t, 3>{1, 2, 3}, ignored), "typed short input rejected");
  }

  // varuint LEB128.
  {
    struct Case { std::uint32_t value; std::string bytes; };
    const std::array<Case, 6> cases = {{
        {0, "00"}, {127, "7f"}, {128, "8001"}, {16383, "ff7f"},
        {16384, "808001"}, {0xffffffffu, "ffffffff0f"},
    }};
    for (const auto& c : cases) {
      std::vector<std::uint8_t> out;
      write_varuint(out, c.value);
      check(hex(out) == c.bytes, "varuint encode " + std::to_string(c.value));
      auto span = std::span<const std::uint8_t>(out);
      std::uint32_t back = 0;
      check(read_varuint(span, back) && back == c.value && span.empty(),
            "varuint roundtrip " + std::to_string(c.value));
    }
    auto truncated = std::array<std::uint8_t, 1>{0x80};
    std::uint32_t value = 0;
    auto span = std::span<const std::uint8_t>(truncated);
    check(!read_varuint(span, value), "truncated varuint rejected");
    auto too_long = std::array<std::uint8_t, 5>{0x80, 0x80, 0x80, 0x80, 0x80};
    span = std::span<const std::uint8_t>(too_long);
    check(!read_varuint(span, value), "overlong varuint rejected");
  }

  // Reliable frame: sequence + command + opaque payload.
  {
    const std::vector<std::uint8_t> payload = {1, 2, 3, 0xfe};
    const auto built = build_reliable(300, 42, payload);
    check(hex(built) == "ac022a010203fe", "reliable frame bytes");
    ReliableFrame frame;
    check(parse_reliable(built, frame), "reliable parse ok");
    check(frame.sequence == 300 && frame.command == 42, "reliable sequence/command");
    check(hex(std::vector<std::uint8_t>(frame.payload.begin(), frame.payload.end())) == "010203fe",
          "reliable payload");
    check(!parse_reliable(std::vector<std::uint8_t>{0x80}, frame), "reliable truncated rejected");
  }

  std::cout << "reliable native test: " << checks << " checks, " << failures << " failures\n";
  return failures == 0 ? 0 : 1;
}
