#include "app/runtime_info.hpp"

#include <charconv>
#include <map>
#include <sstream>
#include <string_view>
#include <thread>
#include <utility>

#if defined(__APPLE__) || defined(__linux__)
#include <sys/utsname.h>
#endif

#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/processor_info.h>
#include <sys/sysctl.h>

#include <memory>
#elif defined(__linux__)
#include <fstream>
#include <set>
#endif

namespace florr::app {
namespace {
std::string trimmed(std::string_view value) {
  const auto begin = value.find_first_not_of(" \t\r\n");
  if (begin == std::string_view::npos) {
    return {};
  }
  return std::string(value.substr(begin, value.find_last_not_of(" \t\r\n") - begin + 1));
}

bool is_virtual_interface(std::string_view name) {
  return name.starts_with("veth") || name.starts_with("docker") || name.starts_with("br-") ||
         name.starts_with("virbr") || name.starts_with("cni") || name.starts_with("flannel") ||
         name.starts_with("cali") || name.starts_with("kube") || name.starts_with("podman") ||
         name.starts_with("dummy");
}

#if defined(__APPLE__)
std::string sysctl_string(const char* name) {
  std::size_t size{};
  if (sysctlbyname(name, nullptr, &size, nullptr, 0) != 0 || size == 0) {
    return {};
  }
  std::string value(size, '\0');
  if (sysctlbyname(name, value.data(), &size, nullptr, 0) != 0) {
    return {};
  }
  value.resize(size);
  while (!value.empty() && value.back() == '\0') {
    value.pop_back();
  }
  return value;
}

unsigned sysctl_count(const char* name) {
  unsigned value{};
  std::size_t size = sizeof(value);
  if (sysctlbyname(name, &value, &size, nullptr, 0) != 0) {
    return 0;
  }
  return value;
}
#elif defined(__linux__)
void linux_cpu_info(RuntimeInfo& info) {
  std::ifstream input("/proc/cpuinfo");
  std::set<std::pair<std::string, std::string>> cores;
  std::string package, core;
  const auto add_core = [&] {
    if (!package.empty() && !core.empty()) {
      cores.emplace(package, core);
    }
    package.clear();
    core.clear();
  };
  std::string line;
  while (std::getline(input, line)) {
    if (trimmed(line).empty()) {
      add_core();
      continue;
    }
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    const auto key = trimmed(std::string_view(line).substr(0, colon));
    const auto value = trimmed(std::string_view(line).substr(colon + 1));
    if (key == "model name" ||
        (info.cpu_model == "unknown" && (key == "Hardware" || key == "Processor"))) {
      if (!value.empty()) {
        info.cpu_model = value;
      }
    } else if (key == "physical id") {
      package = value;
    } else if (key == "core id") {
      core = value;
    }
  }
  add_core();
  info.physical_cores = static_cast<unsigned>(cores.size());
}
#endif

RuntimeInfo detect_runtime() {
  RuntimeInfo info;
  info.logical_cores = std::thread::hardware_concurrency();
#if defined(__APPLE__) || defined(__linux__)
  utsname system{};
  if (uname(&system) == 0) {
    info.os = system.sysname;
    info.os_release = system.release;
    info.os_version = system.version;
    info.architecture = system.machine;
  }
#endif
#if defined(__APPLE__)
  info.cpu_model = sysctl_string("machdep.cpu.brand_string");
  if (info.cpu_model.empty()) {
    info.cpu_model = "unknown";
  }
  info.physical_cores = sysctl_count("hw.physicalcpu");
#elif defined(__linux__)
  linux_cpu_info(info);
#endif
  return info;
}

CpuSnapshot read_cpu_snapshot() {
  CpuSnapshot snapshot;
#if defined(__APPLE__)
  natural_t core_count{};
  processor_info_array_t data{};
  mach_msg_type_number_t count{};
  const auto host = mach_host_self();
  const auto result =
      host_processor_info(host, PROCESSOR_CPU_LOAD_INFO, &core_count, &data, &count);
  mach_port_deallocate(mach_task_self(), host);
  if (result == KERN_SUCCESS) {
    const auto release = [count](integer_t* pointer) {
      vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(pointer),
                    static_cast<vm_size_t>(count) * sizeof(integer_t));
    };
    const std::unique_ptr<integer_t, decltype(release)> storage(data, release);
    if (count >= static_cast<std::size_t>(core_count) * CPU_STATE_MAX) {
      snapshot.wrapping_32bit = true;
      snapshot.cores.reserve(core_count);
      for (unsigned id = 0; id < core_count; ++id) {
        const auto* ticks = data + static_cast<std::size_t>(id) * CPU_STATE_MAX;
        snapshot.cores.push_back({id,
                                  {static_cast<std::uint32_t>(ticks[CPU_STATE_USER]),
                                   static_cast<std::uint32_t>(ticks[CPU_STATE_NICE]),
                                   static_cast<std::uint32_t>(ticks[CPU_STATE_SYSTEM]),
                                   static_cast<std::uint32_t>(ticks[CPU_STATE_IDLE])}});
      }
    }
  }
#elif defined(__linux__)
  std::ifstream input("/proc/stat");
  snapshot.cores = parse_linux_cpu_times(input);
#endif
  snapshot.sampled_at = std::chrono::steady_clock::now();
  return snapshot;
}
}  // namespace

const RuntimeInfo& runtime_info() {
  static const RuntimeInfo info = detect_runtime();
  return info;
}

std::vector<CpuCoreTimes> parse_linux_cpu_times(std::istream& input) {
  std::vector<CpuCoreTimes> cores;
  std::string line;
  while (std::getline(input, line)) {
    std::istringstream row(line);
    std::string label;
    row >> label;
    if (label == "cpu") {
      continue;
    }
    if (!label.starts_with("cpu")) {
      break;
    }
    CpuCoreTimes core;
    const auto [end, error] =
        std::from_chars(label.data() + 3, label.data() + label.size(), core.id);
    if (error != std::errc{} || end != label.data() + label.size()) {
      continue;
    }
    std::size_t state{};
    while (state < core.states.size() && row >> core.states[state]) {
      ++state;
    }
    if (state >= 4 && (state == core.states.size() || row.eof())) {
      cores.push_back(core);
    }
  }
  return cores;
}

void CpuUsageSampler::sample() {
  update(read_cpu_snapshot());
}

void CpuUsageSampler::update(CpuSnapshot snapshot) {
  CpuUsage next;
  next.sampled_at = snapshot.sampled_at;
  next.cores.reserve(snapshot.cores.size());
  const bool comparable = previous_ && !previous_->cores.empty() && !snapshot.cores.empty() &&
                          snapshot.sampled_at > previous_->sampled_at &&
                          snapshot.wrapping_32bit == previous_->wrapping_32bit;
  std::map<unsigned, const CpuCoreTimes*> previous_cores;
  if (comparable) {
    next.sample_window_ms =
        std::chrono::duration<double, std::milli>(snapshot.sampled_at - previous_->sampled_at)
            .count();
    for (const auto& core : previous_->cores) {
      previous_cores.emplace(core.id, &core);
    }
  }
  double busy{}, total{};
  bool complete = comparable && previous_cores.size() == snapshot.cores.size();
  for (const auto& core : snapshot.cores) {
    CpuCoreUsage usage{core.id, std::nullopt};
    const auto before = previous_cores.find(core.id);
    if (before == previous_cores.end()) {
      complete = false;
      next.cores.push_back(usage);
      continue;
    }
    double core_busy{}, core_total{};
    bool valid = true;
    for (std::size_t state = 0; state < core.states.size(); ++state) {
      const auto current = core.states[state];
      const auto previous = before->second->states[state];
      std::uint64_t delta{};
      if (snapshot.wrapping_32bit) {
        delta = static_cast<std::uint32_t>(current - previous);
      } else if (current >= previous) {
        delta = current - previous;
      } else if (state != 4) {
        // Linux iowait can decrease. Other backwards counters invalidate this
        // interval rather than reporting a spike after a reset.
        valid = false;
      }
      core_total += static_cast<double>(delta);
      if (state != 3 && state != 4) {
        core_busy += static_cast<double>(delta);
      }
    }
    if (valid) {
      if (core_total > 0) {
        usage.usage_percent = 100.0 * core_busy / core_total;
      }
      busy += core_busy;
      total += core_total;
    } else {
      complete = false;
    }
    next.cores.push_back(usage);
  }
  if (complete && total > 0) {
    next.usage_percent = 100.0 * busy / total;
  }
  previous_ = std::move(snapshot);
  usage_ = std::move(next);
}

std::vector<NetworkInterfaceCounters> parse_linux_net_dev(std::istream& input) {
  std::vector<NetworkInterfaceCounters> interfaces;
  std::string line;
  while (std::getline(input, line)) {
    const auto colon = line.find(':');
    if (colon == std::string::npos) {
      continue;
    }
    const auto name = trimmed(std::string_view(line).substr(0, colon));
    if (name.empty()) {
      continue;
    }
    std::istringstream row(line.substr(colon + 1));
    std::array<std::uint64_t, 9> cols{};
    std::size_t count{};
    while (count < cols.size() && row >> cols[count]) {
      ++count;
    }
    if (count == cols.size()) {
      interfaces.push_back({name, cols[0], cols[8]});
    }
  }
  return interfaces;
}

TcpSnmpCounters parse_linux_tcp_snmp(std::istream& input) {
  std::string header;
  while (std::getline(input, header)) {
    if (!header.starts_with("Tcp:")) {
      continue;
    }
    std::string values;
    if (!std::getline(input, values) || !values.starts_with("Tcp:")) {
      return {};
    }
    std::istringstream header_stream(header.substr(4));
    std::istringstream values_stream(values.substr(4));
    std::string key;
    std::string raw_val;
    bool has_out{};
    bool has_retrans{};
    TcpSnmpCounters result;
    while (header_stream >> key && values_stream >> raw_val) {
      if (key == "OutSegs" || key == "RetransSegs") {
        std::uint64_t parsed{};
        const auto [end, ec] =
            std::from_chars(raw_val.data(), raw_val.data() + raw_val.size(), parsed);
        if (ec != std::errc{} || end != raw_val.data() + raw_val.size()) {
          return {};
        }
        if (key == "OutSegs") {
          result.out_segs = parsed;
          has_out = true;
        } else {
          result.retrans_segs = parsed;
          has_retrans = true;
        }
      }
    }
    result.valid = has_out && has_retrans;
    return result;
  }
  return {};
}

namespace {
HostNetworkSnapshot read_host_network_snapshot() {
  HostNetworkSnapshot snapshot;
#if defined(__linux__)
  if (std::ifstream net_dev("/proc/net/dev"); net_dev) {
    snapshot.interfaces = parse_linux_net_dev(net_dev);
  }
  if (std::ifstream snmp("/proc/net/snmp"); snmp) {
    snapshot.tcp = parse_linux_tcp_snmp(snmp);
  }
#endif
  snapshot.sampled_at = std::chrono::steady_clock::now();
  return snapshot;
}
}  // namespace

void HostNetworkSampler::sample() {
  update(read_host_network_snapshot());
}

void HostNetworkSampler::update(HostNetworkSnapshot snapshot) {
  HostNetworkUsage next;
  next.sampled_at = snapshot.sampled_at;
  const bool comparable = previous_ && !previous_->interfaces.empty() &&
                          !snapshot.interfaces.empty() &&
                          snapshot.sampled_at > previous_->sampled_at;
  if (comparable) {
    const double dt_sec =
        std::chrono::duration<double>(snapshot.sampled_at - previous_->sampled_at).count();
    next.sample_window_ms = dt_sec * 1000.0;
    std::map<std::string_view, const NetworkInterfaceCounters*> prev_by_name;
    for (const auto& iface : previous_->interfaces) {
      prev_by_name.emplace(iface.name, &iface);
    }
    bool has_primary_non_virtual{};
    for (const auto& iface : snapshot.interfaces) {
      if (iface.name != "lo" && !is_virtual_interface(iface.name) &&
          prev_by_name.contains(iface.name)) {
        has_primary_non_virtual = true;
        break;
      }
    }
    std::uint64_t public_rx_bytes{};
    std::uint64_t public_tx_bytes{};
    std::uint64_t lo_tx_bytes{};
    std::uint64_t best_bytes{};
    std::string best_iface;
    bool matched_any{};
    for (const auto& iface : snapshot.interfaces) {
      const auto it = prev_by_name.find(iface.name);
      if (it == prev_by_name.end()) continue;
      matched_any = true;
      const auto rx_delta =
          iface.rx_bytes >= it->second->rx_bytes ? (iface.rx_bytes - it->second->rx_bytes) : 0;
      const auto tx_delta =
          iface.tx_bytes >= it->second->tx_bytes ? (iface.tx_bytes - it->second->tx_bytes) : 0;
      if (iface.name == "lo") {
        lo_tx_bytes += tx_delta;
        continue;
      }
      if (has_primary_non_virtual && is_virtual_interface(iface.name)) {
        continue;
      }
      public_rx_bytes += rx_delta;
      public_tx_bytes += tx_delta;
      const auto combined = rx_delta + tx_delta;
      if (best_iface.empty() || combined > best_bytes) {
        best_bytes = combined;
        best_iface = iface.name;
      }
    }
    if (matched_any && dt_sec > 0.0) {
      const auto to_mbps = [dt_sec](std::uint64_t bytes) {
        return static_cast<double>(bytes) * 8.0 / (dt_sec * 1e6);
      };
      next.available = true;
      next.interface_name = std::move(best_iface);
      next.public_rx_mbps = to_mbps(public_rx_bytes);
      next.public_tx_mbps = to_mbps(public_tx_bytes);
      next.loopback_mbps = to_mbps(lo_tx_bytes);
      if (previous_->tcp.valid && snapshot.tcp.valid &&
          snapshot.tcp.out_segs >= previous_->tcp.out_segs &&
          snapshot.tcp.retrans_segs >= previous_->tcp.retrans_segs) {
        const auto out_delta = snapshot.tcp.out_segs - previous_->tcp.out_segs;
        const auto retrans_delta = snapshot.tcp.retrans_segs - previous_->tcp.retrans_segs;
        next.tcp_out_segs_per_sec = static_cast<double>(out_delta) / dt_sec;
        next.tcp_retrans_per_sec = static_cast<double>(retrans_delta) / dt_sec;
        next.tcp_retrans_percent =
            out_delta > 0
                ? 100.0 * static_cast<double>(retrans_delta) / static_cast<double>(out_delta)
                : 0.0;
      }
    }
  }
  previous_ = std::move(snapshot);
  usage_ = std::move(next);
}

}  // namespace florr::app
