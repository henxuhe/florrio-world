#pragma once

// Client-side wire codec recovered from build 52618caec8c835bda88ce34c17aa6214ef3f7f84.
// Facts: docs/protocol/codec.md, protocol/builds/52618cae.json,
// docs/protocol/fixtures/codec-original.tsv (500 original observations).
//
// The transform is a per-socket stateful permutation + body XOR. One Codec
// instance per physical WebSocket; the client keeps TX (outgoing C->S) and RX
// (incoming S->C) states independently. This header is exception-free so it can
// be compiled with the client's -fno-exceptions flags.

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace florr::client::wire {

class Codec {
 public:
  using Bytes = std::vector<std::uint8_t>;
  using Table = std::array<std::uint8_t, 100>;

  struct Result {
    bool ok = false;
    Bytes bytes;
  };

  static constexpr std::uint32_t multiplier = 103225;
  static constexpr std::uint32_t increment = 910;
  static constexpr std::uint32_t modulus = 2147483521;
  static constexpr std::uint32_t client_tx_initial = 3714022529;
  static constexpr std::uint32_t client_rx_initial = 3391571840;
  static constexpr std::uint32_t client_permutation_seed = 2746670462;
  static constexpr std::uint32_t server_permutation_seed = 3069121151;
  static constexpr unsigned client_rounds_modulus = 6;
  static constexpr unsigned server_rounds_modulus = 2;
  static constexpr std::size_t body_key_bytes = 4;
  static constexpr unsigned client_reserved[] = {3, 48, 64, 65, 66, 67};
  static constexpr unsigned client_reserved_order[] = {3, 66, 64, 65, 67, 48};
  static constexpr unsigned server_reserved[] = {0, 4, 64};
  static constexpr unsigned server_reserved_order[] = {0, 64, 4};

  static constexpr std::uint32_t next(std::uint32_t& state) {
    state = static_cast<std::uint32_t>(
        (std::uint64_t(state) * multiplier + increment) % modulus);
    return state;
  }

  // One instance per physical socket.
  void reset() {
    tx_ = client_tx_initial;
    rx_ = client_rx_initial;
  }
  void reset(std::uint32_t tx, std::uint32_t rx) {
    tx_ = tx;
    rx_ = rx;
  }
  std::uint32_t tx_state() const { return tx_; }
  std::uint32_t rx_state() const { return rx_; }

  // Client -> server (outer frame).
  Result encode(std::span<const std::uint8_t> frame) {
    return transform(frame, tx_, client_table(), client_rounds_modulus, client_reserved);
  }
  // Server -> client (outer frame).
  Result decode(std::span<const std::uint8_t> frame) {
    return transform(frame, rx_, server_inverse_table(), server_rounds_modulus,
                     server_reserved);
  }

 private:
  std::uint32_t tx_ = client_tx_initial;
  std::uint32_t rx_ = client_rx_initial;

  static Table permutation(std::uint32_t state, std::span<const unsigned> order) {
    Table table{};
    for (unsigned i = 0; i < table.size(); ++i) table[i] = static_cast<std::uint8_t>(i);
    for (unsigned i = 99; i > 0; --i) {
      std::swap(table[i], table[next(state) % (i + 1)]);
    }
    for (unsigned value : order) {
      const auto it = std::find(table.begin(), table.end(), value);
      std::iter_swap(it, table.begin() + value);
    }
    return table;
  }
  static Table invert(const Table& table) {
    Table inverse{};
    for (unsigned i = 0; i < table.size(); ++i) inverse[table[i]] = static_cast<std::uint8_t>(i);
    return inverse;
  }
  static const Table& client_table() {
    static const Table table = permutation(client_permutation_seed, client_reserved_order);
    return table;
  }
  static const Table& server_inverse_table() {
    static const Table table = invert(permutation(server_permutation_seed, server_reserved_order));
    return table;
  }
  static Result transform(std::span<const std::uint8_t> frame, std::uint32_t& state,
                          const Table& table, unsigned count_modulus,
                          std::span<const unsigned> reserved) {
    Result result;
    if (frame.empty()) return result;
    result.bytes.assign(frame.begin(), frame.end());
    if (std::find(reserved.begin(), reserved.end(), result.bytes[0]) != reserved.end()) {
      result.ok = true;
      return result;
    }
    if (result.bytes[0] >= table.size()) return result;
    auto candidate = state;
    const auto count = next(candidate) % count_modulus + 1;
    for (unsigned i = 0; i < count; ++i) result.bytes[0] = table[result.bytes[0]];
    std::array<std::uint8_t, body_key_bytes> key{};
    for (auto& byte : key) byte = static_cast<std::uint8_t>(next(candidate));
    for (std::size_t i = 1; i < result.bytes.size(); ++i) {
      result.bytes[i] ^= key[i % body_key_bytes];
    }
    state = candidate;
    result.ok = true;
    return result;
  }
};

}  // namespace florr::client::wire
