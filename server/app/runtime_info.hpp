#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace florr::app {

struct RuntimeInfo {
  std::string os{"unknown"};
  std::string os_release{"unknown"};
  std::string os_version{"unknown"};
  std::string architecture{"unknown"};
  std::string cpu_model{"unknown"};
  unsigned logical_cores{};
  unsigned physical_cores{};
};

[[nodiscard]] const RuntimeInfo& runtime_info();

struct CpuCoreTimes {
  unsigned id{};
  // user, nice, system, idle, iowait, irq, softirq, steal. Linux guest time
  // already belongs to user/nice and must not be added a second time.
  std::array<std::uint64_t, 8> states{};
};

struct CpuSnapshot {
  std::chrono::steady_clock::time_point sampled_at;
  std::vector<CpuCoreTimes> cores;
  bool wrapping_32bit{};
};

struct CpuCoreUsage {
  unsigned id{};
  std::optional<double> usage_percent;
};

struct CpuUsage {
  std::optional<double> usage_percent;
  std::vector<CpuCoreUsage> cores;
  double sample_window_ms{};
  std::chrono::steady_clock::time_point sampled_at;
};

[[nodiscard]] std::vector<CpuCoreTimes> parse_linux_cpu_times(std::istream& input);

// Sample on the host's event loop; reading usage never waits for a sample.
class CpuUsageSampler {
 public:
  void sample();
  void update(CpuSnapshot snapshot);
  [[nodiscard]] const CpuUsage& usage() const { return usage_; }

 private:
  std::optional<CpuSnapshot> previous_;
  CpuUsage usage_;
};

struct NetworkInterfaceCounters {
  std::string name;
  std::uint64_t rx_bytes{};
  std::uint64_t tx_bytes{};
};

struct TcpSnmpCounters {
  std::uint64_t out_segs{};
  std::uint64_t retrans_segs{};
  bool valid{};
};

struct HostNetworkSnapshot {
  std::chrono::steady_clock::time_point sampled_at;
  std::vector<NetworkInterfaceCounters> interfaces;
  TcpSnmpCounters tcp;
};

struct HostNetworkUsage {
  bool available{};
  std::string interface_name;
  double public_rx_mbps{};
  double public_tx_mbps{};
  double loopback_mbps{};
  double tcp_out_segs_per_sec{};
  double tcp_retrans_per_sec{};
  double tcp_retrans_percent{};
  double sample_window_ms{};
  std::chrono::steady_clock::time_point sampled_at;
};

[[nodiscard]] std::vector<NetworkInterfaceCounters> parse_linux_net_dev(std::istream& input);
[[nodiscard]] TcpSnmpCounters parse_linux_tcp_snmp(std::istream& input);

// Sample host NIC throughput and TCP retransmit counters on Linux (/proc/net/*).
class HostNetworkSampler {
 public:
  void sample();
  void update(HostNetworkSnapshot snapshot);
  [[nodiscard]] const HostNetworkUsage& usage() const { return usage_; }

 private:
  std::optional<HostNetworkSnapshot> previous_;
  HostNetworkUsage usage_;
};

}  // namespace florr::app
