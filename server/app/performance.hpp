#pragma once

#include "app/runtime_info.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace florr::app {

struct TimingSummary {
  double budget_ms{};
  std::size_t samples{}, over_budget_samples{};
  std::optional<double> mean_ms, max_ms, p50_ms, p95_ms, p99_ms, over_budget_percent;
};

// Both recording and reads run on the host event loop. Sort only on inspection,
// keeping measurement overhead independent of the number of retained samples.
class TimingWindow {
 public:
  using Clock = std::chrono::steady_clock;
  static constexpr auto window = std::chrono::seconds(60);
  static constexpr std::size_t sample_limit = 65'536;

  void record(Clock::duration elapsed, Clock::time_point now = Clock::now());
  [[nodiscard]] TimingSummary summarize(std::chrono::nanoseconds budget,
                                        Clock::time_point now = Clock::now()) const;

 private:
  struct Sample {
    Clock::time_point at;
    Clock::duration elapsed;
  };
  std::deque<Sample> samples_;
};

// The host sums per-map AOI and encoding work after the projection barrier.
// Overlapping worker durations can add up to more than publish wall time.
struct BandwidthCounters {
  std::uint64_t total_bytes{};
  std::uint64_t total_frames{};
  std::uint64_t world_delta_bytes{};
  std::uint64_t world_baseline_bytes{};
  std::uint64_t profile_bytes{};
  std::uint64_t guild_bytes{};
  std::uint64_t social_other_bytes{};
  std::uint64_t combat_cmd_bytes{};
  std::uint64_t resume_bytes{};
  void operator+=(const BandwidthCounters& other) noexcept {
    total_bytes += other.total_bytes;
    total_frames += other.total_frames;
    world_delta_bytes += other.world_delta_bytes;
    world_baseline_bytes += other.world_baseline_bytes;
    profile_bytes += other.profile_bytes;
    guild_bytes += other.guild_bytes;
    social_other_bytes += other.social_other_bytes;
    combat_cmd_bytes += other.combat_cmd_bytes;
    resume_bytes += other.resume_bytes;
  }
};

struct BandwidthSummary {
  double window_seconds{};
  double total_mbps{};
  double world_delta_mbps{};
  double world_baseline_mbps{};
  double profile_mbps{};
  double guild_mbps{};
  double social_other_mbps{};
  double combat_cmd_mbps{};
  double resume_mbps{};
  double other_mbps{};
  double frames_per_sec{};
  double avg_frame_bytes{};
  std::size_t connections{};
  std::size_t playing_sessions{};
};

class BandwidthWindow {
 public:
  using Clock = TimingWindow::Clock;
  static constexpr auto window = std::chrono::seconds(10);
  static constexpr std::size_t sample_limit = 8'192;

  void record(const BandwidthCounters& sample, Clock::time_point now = Clock::now());
  [[nodiscard]] BandwidthSummary summarize(std::size_t connections, std::size_t playing_sessions,
                                           Clock::time_point now = Clock::now()) const;

 private:
  struct Entry {
    Clock::time_point at;
    BandwidthCounters counters;
  };
  std::deque<Entry> entries_;
};

struct PhaseDurations {
  using Duration = TimingWindow::Clock::duration;
  Duration database{}, aoi{}, encoding{}, profile_read{}, world_projection{}, publish_control{}, freeze{},
      snapshot_release{}, social_finish{};
  BandwidthCounters bandwidth;
};

struct PhaseTimer {
  TimingWindow::Clock::duration& total;
  TimingWindow::Clock::time_point start = TimingWindow::Clock::now();
  ~PhaseTimer() { total += TimingWindow::Clock::now() - start; }
};

struct MapDiagnostic {
  std::string map_id;
  std::uint64_t tick{};
  double inputs_ms{};
  double petals_ms{};
  double mobs_ms{};
  double projectiles_ms{};
  double ground_petals_ms{};
  double contacts_ms{};
  double drops_ms{};
  double spawning_ms{};
  double total_ms{};
  std::size_t players{};
  std::size_t wild_mobs{};
  std::size_t drops{};
  std::size_t projectiles{};
  std::size_t ground_petals{};
  std::size_t entities{};
};

struct OverBudgetSpike {
  std::int64_t ts_ms{};
  std::string trigger;
  double cycle_ms{};
  double tick_ms{};
  double publish_ms{};
  double control_ms{};
  double freeze_ms{};
  double boundary_drain_ms{};
  double max_boundary_wait_ms{};
  double callback_wait_ms{};
  double database_ms{};
  std::size_t boundary_actions{};
  std::size_t deferred_frames{};
  std::size_t active_mounds{};
  std::size_t online_players{};
  std::size_t total_entities{};
  std::size_t total_mobs{};
  std::size_t total_drops{};
  std::string slowest_map;
  double slowest_map_ms{};
  std::string slowest_map_phase;
  double slowest_map_phase_ms{};
};

struct PhaseSummary {
  TimingSummary database, aoi, encoding;
  std::map<std::string, TimingSummary> maps;
  TimingSummary profile_read, world_projection, delivery;
  TimingSummary publish_control, freeze, callback_wait, boundary_wait, snapshot_release;
  std::size_t snapshot_worlds{}, snapshot_entities{}, snapshot_bytes{}, boundary_queue_peak{};
  TimingSummary social_finish, boundary_drain;
  std::size_t active_mounds{};
  std::uint64_t world_tick{};
  std::vector<MapDiagnostic> map_diagnostics;
  std::vector<OverBudgetSpike> recent_spikes;
  BandwidthSummary bandwidth;
  HostNetworkUsage host_network;
};

struct PipelineCycle {
  using Clock = TimingWindow::Clock;
  Clock::time_point started, simulated, collected, routed, drained, finished;
  Clock::duration callback_wait;
  std::size_t deferred_frames;
};

struct LoopTimingSummary {
  TimingSummary cycle, tick_interval, schedule_delay;
  std::optional<PipelineCycle> slowest_pipeline_cycle;
};

// Cycle work and real timer dispatch are separate: manual development steps
// measure work, but must not invent a real-time cadence or include paused time.
class LoopTimings {
 public:
  using Clock = TimingWindow::Clock;
  void record_dispatch(Clock::time_point started, Clock::time_point deadline);
  void reset_dispatch() { previous_start_.reset(); }
  void record_cycle(Clock::time_point started, Clock::time_point finished);
  void record_pipeline_cycle(const PipelineCycle& cycle);
  [[nodiscard]] LoopTimingSummary summarize(std::chrono::nanoseconds interval,
                                           Clock::time_point now = Clock::now()) const;

 private:
  TimingWindow cycles_, intervals_, delays_;
  std::deque<PipelineCycle> pipeline_cycles_;
  std::optional<Clock::time_point> previous_start_;
};

}  // namespace florr::app
