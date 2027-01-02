// Native (g++) differential test for the recovered client wire codec.
// Reads docs/protocol/fixtures/codec-original.tsv (500 original observations)
// and checks the C++ codec against them.

#include "codec.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

using florr::client::wire::Codec;

[[noreturn]] void die(const char* message) {
  std::cerr << message << "\n";
  std::exit(2);
}

std::vector<std::uint8_t> from_hex(const std::string& hex) {
  std::vector<std::uint8_t> out;
  if (hex.size() % 2 != 0) die("odd hex length");
  out.reserve(hex.size() / 2);
  for (std::size_t i = 0; i < hex.size(); i += 2) {
    auto nibble = [](char c) -> int {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'f') return c - 'a' + 10;
      if (c >= 'A' && c <= 'F') return c - 'A' + 10;
      die("bad hex digit");
    };
    out.push_back(static_cast<std::uint8_t>((nibble(hex[i]) << 4) | nibble(hex[i + 1])));
  }
  return out;
}

std::string to_hex(const std::vector<std::uint8_t>& bytes) {
  static const char* digits = "0123456789abcdef";
  std::string out;
  out.reserve(bytes.size() * 2);
  for (auto b : bytes) {
    out.push_back(digits[b >> 4]);
    out.push_back(digits[b & 0x0f]);
  }
  return out;
}

struct Row {
  std::string operation;
  std::string chain;
  bool accepted = false;
  std::string input;
  std::string output;
  std::uint32_t before_tx = 0;
  std::uint32_t before_rx = 0;
  std::uint32_t after_tx = 0;
  std::uint32_t after_rx = 0;
};

std::vector<Row> load(const std::string& path) {
  std::ifstream in(path);
  if (!in) die("cannot open fixture");
  std::vector<Row> rows;
  std::string line;
  while (std::getline(in, line)) {
    if (line.empty() || line[0] == '#') continue;
    std::istringstream ss(line);
    std::vector<std::string> fields;
    std::string field;
    while (std::getline(ss, field, '\t')) fields.push_back(field);
    if (fields.size() < 9) continue;
    Row row;
    row.operation = fields[0];
    row.chain = fields[1];
    row.accepted = fields[2] == "1";
    row.input = fields[3];
    row.output = fields[4];
    row.before_tx = static_cast<std::uint32_t>(std::stoul(fields[5]));
    row.before_rx = static_cast<std::uint32_t>(std::stoul(fields[6]));
    row.after_tx = static_cast<std::uint32_t>(std::stoul(fields[7]));
    row.after_rx = static_cast<std::uint32_t>(std::stoul(fields[8]));
    rows.push_back(std::move(row));
  }
  return rows;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::cerr << "usage: codec_native_test <codec-original.tsv>\n";
    return 2;
  }
  const auto rows = load(argv[1]);
  std::size_t checked = 0;
  std::size_t failures = 0;

  auto fail = [&](const Row& row, const std::string& message) {
    ++failures;
    std::cerr << "FAIL " << row.operation << " " << row.chain << ": " << message << "\n";
  };

  for (const auto& row : rows) {
    Codec codec;
    codec.reset(row.before_tx, row.before_rx);

    if (!row.accepted) {
      // TSV uses "-" for rejected observations; rebuild the local-policy input.
      std::vector<std::uint8_t> input;
      if (row.chain == "length-0") {
        input.clear();
      } else if (row.chain.rfind("outside-table-", 0) == 0) {
        const auto opcode = static_cast<std::uint8_t>(std::stoi(row.chain.substr(14)));
        input = {opcode, 0xa8, 0xf1, 0x3a, 0x83};
      } else {
        continue;
      }
      bool rejected = false;
      if (row.operation == "encode_client") rejected = !codec.encode(input).ok;
      else if (row.operation == "decode_client") rejected = !codec.encode(input).ok;  // same local policy
      else if (row.operation == "decode_server") rejected = !codec.decode(input).ok;
      else if (row.operation == "encode_server") rejected = !codec.decode(input).ok;
      if (!rejected) fail(row, "expected rejection before advancing state");
      if (codec.tx_state() != row.before_tx || codec.rx_state() != row.before_rx)
        fail(row, "state changed on rejected frame");
      ++checked;
      continue;
    }

    const auto input = from_hex(row.input);

    if (row.operation == "encode_client") {
      const auto result = codec.encode(input);
      if (!result.ok) {
        fail(row, "unexpected rejection");
        continue;
      }
      if (to_hex(result.bytes) != row.output) fail(row, "output mismatch: " + to_hex(result.bytes));
      if (codec.tx_state() != row.after_tx) fail(row, "tx state mismatch");
      if (codec.rx_state() != row.after_rx) fail(row, "rx state mismatch");
      ++checked;
    } else if (row.operation == "encode_server") {
      // Server-side encode output must decode back through the client's RX path.
      const auto result = codec.decode(from_hex(row.output));
      if (!result.ok) {
        fail(row, "unexpected rejection of server frame");
        continue;
      }
      if (to_hex(result.bytes) != row.input)
        fail(row, "client decode of server frame mismatch: " + to_hex(result.bytes));
      if (codec.rx_state() != row.after_rx) fail(row, "rx state mismatch");
      if (codec.tx_state() != row.before_tx) fail(row, "tx state changed by decode");
      ++checked;
    } else if (row.operation == "decode_server") {
      // Server-side decode is not a client operation; check the client RX path
      // can re-encode the decoded body with the client table? Not applicable.
      continue;
    } else if (row.operation == "decode_client") {
      // Server-side decode of a client frame is not a client operation; the
      // client encode path is already covered by encode_client.
      continue;
    }
  }

  std::cout << "codec native test: " << checked << " checks, " << failures << " failures\n";
  return failures == 0 ? 0 : 1;
}
