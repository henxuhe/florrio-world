#include "app/runtime_info.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace app = florr::app;
using namespace std::chrono_literals;

namespace {
void check(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void percent(std::optional<double> actual, double expected, const char* message) {
  check(actual && std::abs(*actual - expected) < 1e-9, message);
}

app::CpuSnapshot snapshot(std::chrono::seconds elapsed, std::vector<app::CpuCoreTimes> cores,
                          bool wrapping_32bit = false) {
  return {std::chrono::steady_clock::time_point(elapsed), std::move(cores), wrapping_32bit};
}

void linux_counters_and_weighted_usage() {
  std::istringstream before("cpu 999 999 999 999 999 999 999 999 999 999\n"
                            "cpu0 100 0 0 100 10 0 0 0 20 0\n"
                            "cpu7 100 0 0 100 10 0 0 0 20 0\n"
                            "intr 1\n");
  std::istringstream after("cpu 999 999 999 999 999 999 999 999 999 999\n"
                           "cpu0 105 5 5 175 10 2 2 6 25 5\n"
                           "cpu7 100 0 0 100 30 0 0 0 20 0\n"
                           "intr 1\n");
  app::CpuUsageSampler sampler;
  sampler.update(snapshot(1s, app::parse_linux_cpu_times(before)));
  check(!sampler.usage().usage_percent && !sampler.usage().cores[0].usage_percent,
        "first sample has no utilization interval");
  sampler.update(snapshot(2s, app::parse_linux_cpu_times(after)));
  check(sampler.usage().cores.size() == 2 && sampler.usage().cores[1].id == 7,
        "kernel CPU ids survive noncontiguous processor numbering");
  percent(sampler.usage().cores[0].usage_percent, 25, "guest time is not counted twice");
  percent(sampler.usage().cores[1].usage_percent, 0, "iowait is idle time");
  percent(sampler.usage().usage_percent, 100.0 * 25 / 120,
          "overall usage weights counter deltas rather than averaging percentages");
  check(sampler.usage().sample_window_ms == 1000, "sample window records actual elapsed time");

  std::istringstream malformed("cpu 1 2 3 4\ncpux 1 2 3 4\ncpu0 1 2\ncpu2 1 2 3 4\n");
  const auto cores = app::parse_linux_cpu_times(malformed);
  check(cores.size() == 1 && cores[0].id == 2 && cores[0].states[7] == 0,
        "parser rejects invalid rows and accepts older four-state counters");
}

void wrapping_counters() {
  app::CpuUsageSampler sampler;
  sampler.update(snapshot(1s, {{0, {0xfffffff0, 0, 0, 0xfffffff8}}}, true));
  sampler.update(snapshot(2s, {{0, {0x10, 0, 0, 0x08}}}, true));
  percent(sampler.usage().usage_percent, 100.0 * 32 / 48,
          "Mach 32-bit counters wrap independently by state");
}

void missing_reset_and_idle_counters() {
  app::CpuUsageSampler sampler;
  sampler.update(snapshot(1s, {{0, {100, 0, 0, 100}}, {3, {100, 0, 0, 100}}}));
  sampler.update(snapshot(2s, {{3, {150, 0, 0, 150}}, {0, {1, 0, 0, 1}}}));
  check(!sampler.usage().usage_percent && !sampler.usage().cores[1].usage_percent,
        "counter resets invalidate the interval without a false utilization spike");
  percent(sampler.usage().cores[0].usage_percent, 50,
          "core matching follows ids when the snapshot order changes");

  sampler.update(snapshot(3s, {{0, {21, 0, 0, 81}}, {7, {100, 0, 0, 100}}}));
  check(!sampler.usage().usage_percent && !sampler.usage().cores[1].usage_percent,
        "new cores require their own baseline");
  percent(sampler.usage().cores[0].usage_percent, 20, "unchanged cores keep a valid interval");
  sampler.update(snapshot(4s, {}));
  check(!sampler.usage().usage_percent && sampler.usage().cores.empty(),
        "failed sampling clears stale usage");
  sampler.update(snapshot(5s, {{0, {100, 0, 0, 100, 20}}}));
  check(!sampler.usage().usage_percent, "recovery starts with a fresh baseline");
  sampler.update(snapshot(6s, {{0, {150, 0, 0, 150, 10}}}));
  percent(sampler.usage().usage_percent, 50, "decreasing Linux iowait is clamped to zero");
  sampler.update(snapshot(7s, {{0, {150, 0, 0, 150, 10}}}));
  check(!sampler.usage().usage_percent, "unchanged counters have no measurable interval");
  sampler.update(snapshot(7s, {{0, {200, 0, 0, 200, 10}}}));
  check(!sampler.usage().usage_percent && sampler.usage().sample_window_ms == 0,
        "nonpositive time intervals do not produce usage");
}

void live_sampling() {
  app::CpuUsageSampler sampler;
  sampler.sample();
#if defined(__APPLE__) || defined(__linux__)
  check(!sampler.usage().cores.empty(), "supported platforms read current per-core counters");
#endif
  check(!sampler.usage().usage_percent, "live sampling also waits for a complete interval");
  sampler.sample();
  for (const auto& core : sampler.usage().cores) {
    check(!core.usage_percent || (*core.usage_percent >= 0 && *core.usage_percent <= 100),
          "live core utilization remains a bounded percentage");
  }
}

void linux_network_and_tcp_sampling() {
  std::istringstream dev_before(
      "Inter-|   Receive                                                |  Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
      "    lo: 1000000    100    0    0    0     0          0         0  1000000    100    0    0    0     0       0          0\n"
      "enp10s0: 5000000   200    0    0    0     0          0         0 10000000    300    0    0    0     0       0          0\n"
      "docker0: 2000000    50    0    0    0     0          0         0  2000000     50    0    0    0     0       0          0\n");
  std::istringstream dev_after(
      "Inter-|   Receive                                                |  Transmit\n"
      " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n"
      "    lo: 11000000   200    0    0    0     0          0         0 11000000    200    0    0    0     0       0          0\n"
      "enp10s0: 7500000   300    0    0    0     0          0         0 22500000    500    0    0    0     0       0          0\n"
      "docker0: 9000000    90    0    0    0     0          0         0  9000000     90    0    0    0     0       0          0\n");
  std::istringstream snmp_before(
      "Ip: Forwarding DefaultTTL\n"
      "Ip: 1 64\n"
      "Tcp: RtoAlgorithm RtoMin RtoMax MaxConn ActiveOpens PassiveOpens AttemptFails EstabResets CurrEstab InSegs OutSegs RetransSegs InErrs OutRsts\n"
      "Tcp: 1 200 120000 -1 10 20 0 0 5 100000 500000 1000 0 0\n");
  std::istringstream snmp_after(
      "Ip: Forwarding DefaultTTL\n"
      "Ip: 1 64\n"
      "Tcp: RtoAlgorithm RtoMin RtoMax MaxConn ActiveOpens PassiveOpens AttemptFails EstabResets CurrEstab InSegs OutSegs RetransSegs InErrs OutRsts\n"
      "Tcp: 1 200 120000 -1 10 20 0 0 5 110000 600000 1500 0 0\n");

  const auto if1 = app::parse_linux_net_dev(dev_before);
  const auto if2 = app::parse_linux_net_dev(dev_after);
  const auto tcp1 = app::parse_linux_tcp_snmp(snmp_before);
  const auto tcp2 = app::parse_linux_tcp_snmp(snmp_after);
  check(if1.size() == 3 && if2.size() == 3, "parse_linux_net_dev parses all interfaces");
  check(tcp1.valid && tcp2.valid && tcp1.out_segs == 500000 && tcp2.retrans_segs == 1500,
        "parse_linux_tcp_snmp extracts OutSegs and RetransSegs");

  app::HostNetworkSampler sampler;
  sampler.update({std::chrono::steady_clock::time_point(1s), if1, tcp1});
  check(!sampler.usage().available, "first network sample has no rate interval");

  sampler.update({std::chrono::steady_clock::time_point(2s), if2, tcp2});
  const auto& u = sampler.usage();
  check(u.available, "second network sample marks host network available");
  check(u.interface_name == "enp10s0",
        "primary physical NIC is selected while virtual docker0 is excluded");
  // enp10s0 rx delta = 2.5MB -> 20 Mbps, tx delta = 12.5MB -> 100 Mbps, lo tx delta = 10MB -> 80 Mbps
  check(std::abs(u.public_rx_mbps - 20.0) < 1e-6, "public RX Mbps calculation");
  check(std::abs(u.public_tx_mbps - 100.0) < 1e-6, "public TX Mbps calculation");
  check(std::abs(u.loopback_mbps - 80.0) < 1e-6, "loopback Mbps calculation");
  // OutSegs delta = 100,000/s, RetransSegs delta = 500/s -> 0.5%
  check(std::abs(u.tcp_out_segs_per_sec - 100000.0) < 1e-6, "TCP OutSegs/s calculation");
  check(std::abs(u.tcp_retrans_per_sec - 500.0) < 1e-6, "TCP Retrans/s calculation");
  check(std::abs(u.tcp_retrans_percent - 0.5) < 1e-6, "TCP retransmit percent calculation");
  check(std::abs(u.sample_window_ms - 1000.0) < 1e-6, "network sample window ms");

  // Counter decrease is clamped safely instead of producing huge underflow spikes.
  sampler.update({std::chrono::steady_clock::time_point(3s), if1, tcp1});
  check(sampler.usage().available && sampler.usage().public_tx_mbps == 0.0 &&
            sampler.usage().tcp_retrans_percent == 0.0,
        "backwards counters clamp safely to zero");
}
}  // namespace

int main() {
  try {
    linux_counters_and_weighted_usage();
    wrapping_counters();
    missing_reset_and_idle_counters();
    live_sampling();
    linux_network_and_tcp_sampling();
    std::cout << "runtime CPU and network sampling contracts passed\n";
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
