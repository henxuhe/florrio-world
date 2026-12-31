#include "core/activity_log.hpp"

#include "core/json.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <optional>

namespace florr::core {
namespace {

constexpr std::int64_t kUtc8OffsetMs = 8LL * 3600LL * 1000LL;
constexpr std::int64_t kMsPerDay = 86400LL * 1000LL;

struct CivilDate {
  std::int64_t year{};
  unsigned month{};
  unsigned day{};
};

// Howard Hinnant's civil-from-days algorithm (pure integer, TZ-independent).
CivilDate civil_from_days(std::int64_t z) {
  z += 719468;
  const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const auto doe = static_cast<std::uint64_t>(z - era * 146097);
  const std::uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  std::int64_t y = static_cast<std::int64_t>(yoe) + era * 400;
  const std::uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const std::uint64_t mp = (5 * doy + 2) / 153;
  const unsigned d = static_cast<unsigned>(doy - (153 * mp + 2) / 5 + 1);
  const unsigned m = static_cast<unsigned>(mp < 10 ? mp + 3 : mp - 9);
  y += (m <= 2 ? 1 : 0);
  return {y, m, d};
}

std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d) {
  y -= m <= 2 ? 1 : 0;
  const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
  const auto yoe = static_cast<std::uint64_t>(y - era * 400);
  const std::uint64_t doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  const std::uint64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

std::int64_t utc8_day_number(std::int64_t unix_ms) {
  const std::int64_t shifted = unix_ms + kUtc8OffsetMs;
  return shifted >= 0 ? shifted / kMsPerDay : (shifted - kMsPerDay + 1) / kMsPerDay;
}

std::int64_t now_unix_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::system_clock::now().time_since_epoch())
      .count();
}

std::string sanitize_ua(std::string_view raw) {
  constexpr std::size_t kMaxUa = 240;
  std::string out;
  out.reserve(std::min(raw.size(), kMaxUa));
  for (const unsigned char c : raw) {
    if (out.size() >= kMaxUa) break;
    if (c < 0x20 || c == 0x7f) continue;
    out.push_back(static_cast<char>(c));
  }
  return out;
}

bool contains_ci(std::string_view haystack, std::string_view needle) {
  if (needle.empty() || haystack.size() < needle.size()) return false;
  for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
    bool match = true;
    for (std::size_t j = 0; j < needle.size(); ++j) {
      unsigned char a = static_cast<unsigned char>(haystack[i + j]);
      unsigned char b = static_cast<unsigned char>(needle[j]);
      if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a - 'A' + 'a');
      if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b - 'A' + 'a');
      if (a != b) {
        match = false;
        break;
      }
    }
    if (match) return true;
  }
  return false;
}

std::optional<std::int64_t> parse_log_filename_day(std::string_view name) {
  // Format: activity-YYYY-MM-DD.jsonl (25 chars)
  if (name.size() != 25 || !name.starts_with("activity-") || !name.ends_with(".jsonl")) {
    return std::nullopt;
  }
  if (name[13] != '-' || name[16] != '-') return std::nullopt;
  auto parse_digits = [&](std::size_t pos, std::size_t len) -> std::optional<int> {
    int v = 0;
    for (std::size_t i = 0; i < len; ++i) {
      const char c = name[pos + i];
      if (c < '0' || c > '9') return std::nullopt;
      v = v * 10 + (c - '0');
    }
    return v;
  };
  const auto y = parse_digits(9, 4);
  const auto m = parse_digits(14, 2);
  const auto d = parse_digits(17, 2);
  if (!y || !m || !d || *m < 1 || *m > 12 || *d < 1 || *d > 31) return std::nullopt;
  return days_from_civil(*y, static_cast<unsigned>(*m), static_cast<unsigned>(*d));
}

}  // namespace

ParsedUserAgent parse_user_agent(std::string_view ua) {
  ParsedUserAgent out{"Unknown", "Unknown"};
  if (ua.empty()) return out;

  if (contains_ci(ua, "MicroMessenger")) out.browser = "WeChat";
  else if (contains_ci(ua, "QQBrowser") || contains_ci(ua, " QQ/")) out.browser = "QQ";
  else if (contains_ci(ua, "Edg/") || contains_ci(ua, "EdgA/") || contains_ci(ua, "EdgiOS/")) {
    out.browser = "Edge";
  } else if (contains_ci(ua, "OPR/") || contains_ci(ua, "Opera")) {
    out.browser = "Opera";
  } else if (contains_ci(ua, "Electron/")) {
    out.browser = "Electron";
  } else if (contains_ci(ua, "Firefox/") || contains_ci(ua, "FxiOS/")) {
    out.browser = "Firefox";
  } else if (contains_ci(ua, "Chrome/") || contains_ci(ua, "CriOS/")) {
    out.browser = "Chrome";
  } else if (contains_ci(ua, "Safari/")) {
    out.browser = "Safari";
  } else if (contains_ci(ua, "curl/")) {
    out.browser = "curl";
  } else if (contains_ci(ua, "python")) {
    out.browser = "Python";
  } else if (contains_ci(ua, "node")) {
    out.browser = "Node";
  }

  if (contains_ci(ua, "Android")) out.os = "Android";
  else if (contains_ci(ua, "iPhone") || contains_ci(ua, "iPad") || contains_ci(ua, "iPod")) {
    out.os = "iOS";
  } else if (contains_ci(ua, "Windows")) {
    out.os = "Windows";
  } else if (contains_ci(ua, "CrOS")) {
    out.os = "ChromeOS";
  } else if (contains_ci(ua, "Mac OS X") || contains_ci(ua, "Macintosh")) {
    out.os = "macOS";
  } else if (contains_ci(ua, "Linux")) {
    out.os = "Linux";
  }
  return out;
}

std::string format_utc8_date(std::int64_t unix_ms) {
  const auto date = civil_from_days(utc8_day_number(unix_ms));
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%04lld-%02u-%02u",
                static_cast<long long>(date.year), date.month, date.day);
  return std::string(buf);
}

std::string format_utc8_iso(std::int64_t unix_ms) {
  const std::int64_t shifted = unix_ms + kUtc8OffsetMs;
  const std::int64_t day = utc8_day_number(unix_ms);
  const auto date = civil_from_days(day);
  std::int64_t rem = shifted - day * kMsPerDay;
  if (rem < 0) rem += kMsPerDay;
  const unsigned hour = static_cast<unsigned>(rem / 3600000LL);
  rem %= 3600000LL;
  const unsigned minute = static_cast<unsigned>(rem / 60000LL);
  rem %= 60000LL;
  const unsigned second = static_cast<unsigned>(rem / 1000LL);
  const unsigned millis = static_cast<unsigned>(rem % 1000LL);
  char buf[48];
  std::snprintf(buf, sizeof(buf), "%04lld-%02u-%02uT%02u:%02u:%02u.%03u+08:00",
                static_cast<long long>(date.year), date.month, date.day, hour, minute, second,
                millis);
  return std::string(buf);
}

ActivityLog::ActivityLog(Config config) : config_(std::move(config)) {
  if (config_.max_queue == 0) config_.max_queue = 65536;
  if (config_.recent_limit == 0) config_.recent_limit = 500;
  if (config_.aggregation_window_ms == 0) config_.aggregation_window_ms = 60000;
  enabled_ = !config_.directory.empty() || !config_.write_files;
  if (!enabled_) return;
  if (config_.write_files) {
    std::error_code ec;
    std::filesystem::create_directories(config_.directory, ec);
    if (ec) {
      enabled_ = false;
      return;
    }
  }
  worker_ = std::thread([this] { worker_loop(); });
}

ActivityLog::~ActivityLog() {
  if (!enabled_) return;
  {
    std::lock_guard lock(queue_mutex_);
    stopping_ = true;
  }
  queue_cv_.notify_one();
  if (worker_.joinable()) worker_.join();
}

void ActivityLog::record(Event event) {
  if (!enabled_) return;
  if (event.ts_ms <= 0) event.ts_ms = now_unix_ms();
  bool notify = false;
  {
    std::lock_guard lock(queue_mutex_);
    if (stopping_) return;
    if (queue_.size() >= config_.max_queue) {
      dropped_events_.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    const bool was_empty = queue_.empty();
    queue_.push_back(std::move(event));
    notify = was_empty || queue_.size() >= 256;
  }
  if (notify) queue_cv_.notify_one();
}

void ActivityLog::flush(bool flush_aggregations) {
  if (!enabled_) return;
  std::unique_lock lock(queue_mutex_);
  if (stopping_) return;
  const auto target = ++flush_requested_;
  if (flush_aggregations) flush_aggregations_requested_ = true;
  queue_cv_.notify_one();
  flush_cv_.wait(lock, [&] { return flush_completed_ >= target || stopping_; });
}

std::vector<std::string> ActivityLog::recent(std::size_t limit, std::string_view account_filter,
                                             std::string_view event_filter) const {
  std::vector<std::string> out;
  if (!enabled_ || limit == 0) return out;
  std::lock_guard lock(recent_mutex_);
  out.reserve(std::min(limit, recent_.size()));
  for (auto it = recent_.rbegin(); it != recent_.rend() && out.size() < limit; ++it) {
    if (!account_filter.empty() && it->account != account_filter) continue;
    if (!event_filter.empty() && it->event != event_filter) continue;
    out.push_back(it->line);
  }
  return out;
}

ActivityLog::Stats ActivityLog::stats() const {
  Stats s;
  s.enabled = enabled_;
  s.written_lines = written_lines_.load(std::memory_order_relaxed);
  s.aggregated_events = aggregated_events_.load(std::memory_order_relaxed);
  s.dropped_events = dropped_events_.load(std::memory_order_relaxed);
  s.retention_days = config_.retention_days;
  s.window_ms = config_.aggregation_window_ms;
  s.directory = config_.directory.string();
  {
    std::lock_guard lock(queue_mutex_);
    s.queued = queue_.size();
  }
  {
    std::lock_guard lock(recent_mutex_);
    s.active_file = active_file_name_;
  }
  return s;
}

void ActivityLog::worker_loop() {
  std::deque<Event> batch;
  std::int64_t last_flush_check_ms = now_unix_ms();
  for (;;) {
    bool do_flush = false;
    bool flush_aggs = false;
    std::uint64_t flush_target = 0;
    bool stopping = false;
    {
      std::unique_lock lock(queue_mutex_);
      queue_cv_.wait_for(lock, std::chrono::milliseconds(200), [&] {
        return !queue_.empty() || stopping_ || flush_requested_ > flush_completed_;
      });
      batch.swap(queue_);
      stopping = stopping_;
      if (flush_requested_ > flush_completed_) {
        do_flush = true;
        flush_target = flush_requested_;
        flush_aggs = flush_aggregations_requested_;
        flush_aggregations_requested_ = false;
      }
    }
    std::int64_t latest_ts = now_unix_ms();
    for (auto& ev : batch) {
      if (ev.ts_ms > latest_ts) latest_ts = ev.ts_ms;
      process_event(std::move(ev));
    }
    batch.clear();

    const std::int64_t now_ms = std::max(latest_ts, now_unix_ms());
    if (stopping || (do_flush && flush_aggs)) {
      flush_expired_aggregations(now_ms, true);
      last_flush_check_ms = now_ms;
    } else if (now_ms - last_flush_check_ms >= 500 ||
               craft_buckets_.size() > 8192 || km_buckets_.size() > 4096 ||
               pickup_buckets_.size() > 4096 || equipment_buckets_.size() > 4096 ||
               talents_buckets_.size() > 4096) {
      flush_expired_aggregations(now_ms, false);
      last_flush_check_ms = now_ms;
    }
    if (file_.is_open()) {
      file_.flush();
    }
    if (do_flush) {
      std::lock_guard lock(queue_mutex_);
      flush_completed_ = std::max(flush_completed_, flush_target);
      flush_cv_.notify_all();
    }
    if (stopping) {
      // Drain any events pushed right before stopping_ became true.
      std::deque<Event> tail;
      {
        std::lock_guard lock(queue_mutex_);
        tail.swap(queue_);
      }
      for (auto& ev : tail) process_event(std::move(ev));
      flush_expired_aggregations(now_unix_ms(), true);
      if (file_.is_open()) {
        file_.flush();
        file_.close();
      }
      std::lock_guard lock(queue_mutex_);
      flush_completed_ = flush_requested_;
      flush_cv_.notify_all();
      return;
    }
  }
}

void ActivityLog::process_event(Event&& ev) {
  if (ev.kind == Kind::craft && !ev.force_immediate && ev.rarity < 7) {
    CraftKey key{ev.account, ev.item_type, ev.rarity};
    auto [it, inserted] = craft_buckets_.try_emplace(key);
    auto& agg = it->second;
    if (inserted) {
      agg.first_ts_ms = ev.ts_ms;
    } else if (ev.ts_ms - agg.first_ts_ms >= static_cast<std::int64_t>(config_.aggregation_window_ms)) {
      emit_craft_bucket(key, agg);
      agg = CraftAgg{};
      agg.first_ts_ms = ev.ts_ms;
    }
    agg.last_ts_ms = ev.ts_ms;
    if (!ev.name.empty()) agg.name = ev.name;
    if (!ev.ip.empty()) agg.ip = ev.ip;
    if (!ev.ua.empty()) agg.ua = ev.ua;
    if (!ev.map.empty()) agg.map = ev.map;
    agg.attempts += std::max<std::uint64_t>(1, ev.attempts);
    agg.successes += ev.successes;
    agg.consumed += ev.consumed;
    agg.produced += ev.produced;
    aggregated_events_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  if (ev.kind == Kind::km && !ev.force_immediate && ev.rarity < 7) {
    AccountMapKey key{ev.account, ev.map};
    auto [it, inserted] = km_buckets_.try_emplace(key);
    auto& agg = it->second;
    if (inserted) {
      agg.first_ts_ms = ev.ts_ms;
    } else if (ev.ts_ms - agg.first_ts_ms >= static_cast<std::int64_t>(config_.aggregation_window_ms) ||
               agg.mobs.size() >= 64) {
      emit_km_bucket(key, agg);
      agg = KmAgg{};
      agg.first_ts_ms = ev.ts_ms;
    }
    agg.last_ts_ms = ev.ts_ms;
    if (!ev.name.empty()) agg.name = ev.name;
    if (!ev.ip.empty()) agg.ip = ev.ip;
    if (!ev.ua.empty()) agg.ua = ev.ua;
    const auto inc = std::max<std::uint64_t>(1, ev.count);
    agg.total_kills += inc;
    agg.total_xp += ev.xp;
    agg.mobs[{ev.item_type, ev.rarity}] += inc;
    aggregated_events_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  if (ev.kind == Kind::pickup && !ev.force_immediate && ev.rarity < 7) {
    AccountMapKey key{ev.account, ev.map};
    auto [it, inserted] = pickup_buckets_.try_emplace(key);
    auto& agg = it->second;
    if (inserted) {
      agg.first_ts_ms = ev.ts_ms;
    } else if (ev.ts_ms - agg.first_ts_ms >= static_cast<std::int64_t>(config_.aggregation_window_ms) ||
               agg.items.size() >= 64) {
      emit_pickup_bucket(key, agg);
      agg = PickupAgg{};
      agg.first_ts_ms = ev.ts_ms;
    }
    agg.last_ts_ms = ev.ts_ms;
    if (!ev.name.empty()) agg.name = ev.name;
    if (!ev.ip.empty()) agg.ip = ev.ip;
    if (!ev.ua.empty()) agg.ua = ev.ua;
    const auto inc = std::max<std::uint64_t>(1, ev.count);
    agg.total_stacks += 1;
    agg.total_count += inc;
    agg.items[{ev.item_type, ev.rarity}] += inc;
    aggregated_events_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  if (ev.kind == Kind::equipment && !ev.force_immediate) {
    AccountMapKey key{ev.account, ev.map};
    auto [it, inserted] = equipment_buckets_.try_emplace(key);
    auto& agg = it->second;
    if (inserted) {
      agg.first_ts_ms = ev.ts_ms;
    } else if (ev.ts_ms - agg.first_ts_ms >=
               static_cast<std::int64_t>(config_.aggregation_window_ms)) {
      emit_equipment_bucket(key, agg);
      agg = EquipmentAgg{};
      agg.first_ts_ms = ev.ts_ms;
    }
    agg.last_ts_ms = ev.ts_ms;
    if (!ev.name.empty()) agg.name = ev.name;
    if (!ev.ip.empty()) agg.ip = ev.ip;
    if (!ev.ua.empty()) agg.ua = ev.ua;
    agg.changes += 1;
    agg.ops[ev.item_type] += 1;
    agg.last_op = ev.item_type;
    agg.last_items = ev.count;
    if (ev.rarity >= 0) agg.last_loadout = ev.rarity;
    aggregated_events_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  if (ev.kind == Kind::talents && !ev.force_immediate) {
    AccountMapKey key{ev.account, ev.map};
    auto [it, inserted] = talents_buckets_.try_emplace(key);
    auto& agg = it->second;
    if (inserted) {
      agg.first_ts_ms = ev.ts_ms;
    } else if (ev.ts_ms - agg.first_ts_ms >=
               static_cast<std::int64_t>(config_.aggregation_window_ms)) {
      emit_talents_bucket(key, agg);
      agg = TalentsAgg{};
      agg.first_ts_ms = ev.ts_ms;
    }
    agg.last_ts_ms = ev.ts_ms;
    if (!ev.name.empty()) agg.name = ev.name;
    if (!ev.ip.empty()) agg.ip = ev.ip;
    if (!ev.ua.empty()) agg.ua = ev.ua;
    agg.changes += 1;
    if (ev.detail_json == "reset") ++agg.reset_count;
    else if (ev.detail_json == "refund") ++agg.refund_count;
    else ++agg.buy_count;
    agg.last_action = ev.detail_json.empty() ? "buy" : ev.detail_json;
    agg.last_talent = ev.rarity;
    aggregated_events_.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  // Discrete event OR Super+ craft/km/pickup written immediately.
  if (ev.detail_json.empty()) {
    if (ev.kind == Kind::craft) {
      ev.detail_json = "{\"petalType\":" + std::to_string(ev.item_type) +
                       ",\"rarity\":" + std::to_string(ev.rarity) +
                       ",\"attempts\":" + std::to_string(std::max<std::uint64_t>(1, ev.attempts)) +
                       ",\"successes\":" + std::to_string(ev.successes) +
                       ",\"consumed\":" + std::to_string(ev.consumed) +
                       ",\"produced\":" + std::to_string(ev.produced) + "}";
    } else if (ev.kind == Kind::km) {
      ev.detail_json = "{\"mobType\":" + std::to_string(ev.item_type) +
                       ",\"rarity\":" + std::to_string(ev.rarity) +
                       ",\"xp\":" + std::to_string(ev.xp) + "}";
    } else if (ev.kind == Kind::pickup) {
      ev.detail_json = "{\"petalType\":" + std::to_string(ev.item_type) +
                       ",\"rarity\":" + std::to_string(ev.rarity) +
                       ",\"count\":" + std::to_string(std::max<std::uint64_t>(1, ev.count)) + "}";
    } else {
      ev.detail_json = "{}";
    }
  }
  emit_line(ev.ts_ms, ev.event.empty() ? "event" : ev.event, ev.account, ev.name, ev.ip, ev.ua,
            ev.map, ev.detail_json);
}

void ActivityLog::flush_expired_aggregations(std::int64_t now_ms, bool force_all) {
  const auto window = static_cast<std::int64_t>(config_.aggregation_window_ms);
  const bool craft_overflow = craft_buckets_.size() > 8192;
  for (auto it = craft_buckets_.begin(); it != craft_buckets_.end();) {
    if (force_all || craft_overflow || now_ms - it->second.first_ts_ms >= window) {
      emit_craft_bucket(it->first, it->second);
      it = craft_buckets_.erase(it);
    } else {
      ++it;
    }
  }
  const bool km_overflow = km_buckets_.size() > 4096;
  for (auto it = km_buckets_.begin(); it != km_buckets_.end();) {
    if (force_all || km_overflow || now_ms - it->second.first_ts_ms >= window) {
      emit_km_bucket(it->first, it->second);
      it = km_buckets_.erase(it);
    } else {
      ++it;
    }
  }
  const bool pickup_overflow = pickup_buckets_.size() > 4096;
  for (auto it = pickup_buckets_.begin(); it != pickup_buckets_.end();) {
    if (force_all || pickup_overflow || now_ms - it->second.first_ts_ms >= window) {
      emit_pickup_bucket(it->first, it->second);
      it = pickup_buckets_.erase(it);
    } else {
      ++it;
    }
  }
  const bool equip_overflow = equipment_buckets_.size() > 4096;
  for (auto it = equipment_buckets_.begin(); it != equipment_buckets_.end();) {
    if (force_all || equip_overflow || now_ms - it->second.first_ts_ms >= window) {
      emit_equipment_bucket(it->first, it->second);
      it = equipment_buckets_.erase(it);
    } else {
      ++it;
    }
  }
  const bool talents_overflow = talents_buckets_.size() > 4096;
  for (auto it = talents_buckets_.begin(); it != talents_buckets_.end();) {
    if (force_all || talents_overflow || now_ms - it->second.first_ts_ms >= window) {
      emit_talents_bucket(it->first, it->second);
      it = talents_buckets_.erase(it);
    } else {
      ++it;
    }
  }
}

void ActivityLog::emit_craft_bucket(const CraftKey& key, const CraftAgg& agg) {
  const auto span_ms = std::max<std::int64_t>(0, agg.last_ts_ms - agg.first_ts_ms);
  std::string detail =
      "{\"petalType\":" + std::to_string(key.type) +
      ",\"rarity\":" + std::to_string(key.rarity) +
      ",\"attempts\":" + std::to_string(agg.attempts) +
      ",\"successes\":" + std::to_string(agg.successes) +
      ",\"consumed\":" + std::to_string(agg.consumed) +
      ",\"produced\":" + std::to_string(agg.produced) +
      ",\"firstTs\":" + std::to_string(agg.first_ts_ms) +
      ",\"windowMs\":" + std::to_string(span_ms) + "}";
  emit_line(agg.last_ts_ms, "craft_agg", key.account, agg.name, agg.ip, agg.ua, agg.map, detail,
            false);
}

void ActivityLog::emit_km_bucket(const AccountMapKey& key, const KmAgg& agg) {
  const auto span_ms = std::max<std::int64_t>(0, agg.last_ts_ms - agg.first_ts_ms);
  std::string detail =
      "{\"kills\":" + std::to_string(agg.total_kills) +
      ",\"xp\":" + std::to_string(agg.total_xp) +
      ",\"firstTs\":" + std::to_string(agg.first_ts_ms) +
      ",\"windowMs\":" + std::to_string(span_ms) + ",\"mobs\":{";
  bool first = true;
  for (const auto& [mob_key, cnt] : agg.mobs) {
    if (!first) detail += ',';
    first = false;
    detail += '"' + std::to_string(mob_key.first) + ':' + std::to_string(mob_key.second) +
              "\":" + std::to_string(cnt);
  }
  detail += "}}";
  emit_line(agg.last_ts_ms, "km_agg", key.account, agg.name, agg.ip, agg.ua, key.map, detail,
            false);
}

void ActivityLog::emit_pickup_bucket(const AccountMapKey& key, const PickupAgg& agg) {
  const auto span_ms = std::max<std::int64_t>(0, agg.last_ts_ms - agg.first_ts_ms);
  std::string detail =
      "{\"stacks\":" + std::to_string(agg.total_stacks) +
      ",\"totalCount\":" + std::to_string(agg.total_count) +
      ",\"firstTs\":" + std::to_string(agg.first_ts_ms) +
      ",\"windowMs\":" + std::to_string(span_ms) + ",\"items\":{";
  bool first = true;
  for (const auto& [item_key, cnt] : agg.items) {
    if (!first) detail += ',';
    first = false;
    detail += '"' + std::to_string(item_key.first) + ':' + std::to_string(item_key.second) +
              "\":" + std::to_string(cnt);
  }
  detail += "}}";
  emit_line(agg.last_ts_ms, "pickup_agg", key.account, agg.name, agg.ip, agg.ua, key.map, detail,
            false);
}

void ActivityLog::emit_equipment_bucket(const AccountMapKey& key, const EquipmentAgg& agg) {
  const auto span_ms = std::max<std::int64_t>(0, agg.last_ts_ms - agg.first_ts_ms);
  std::string detail =
      "{\"changes\":" + std::to_string(agg.changes) +
      ",\"lastOp\":" + std::to_string(agg.last_op) +
      ",\"lastItems\":" + std::to_string(agg.last_items) +
      (agg.last_loadout >= 0 ? ",\"lastLoadout\":" + std::to_string(agg.last_loadout)
                             : std::string{}) +
      ",\"firstTs\":" + std::to_string(agg.first_ts_ms) +
      ",\"windowMs\":" + std::to_string(span_ms) + ",\"ops\":{";
  bool first = true;
  for (const auto& [op, cnt] : agg.ops) {
    if (!first) detail += ',';
    first = false;
    detail += '"' + std::to_string(op) + "\":" + std::to_string(cnt);
  }
  detail += "}}";
  emit_line(agg.last_ts_ms, "equipment_agg", key.account, agg.name, agg.ip, agg.ua, key.map, detail,
            false);
}

void ActivityLog::emit_talents_bucket(const AccountMapKey& key, const TalentsAgg& agg) {
  const auto span_ms = std::max<std::int64_t>(0, agg.last_ts_ms - agg.first_ts_ms);
  std::string detail =
      "{\"changes\":" + std::to_string(agg.changes) +
      ",\"buy\":" + std::to_string(agg.buy_count) +
      ",\"refund\":" + std::to_string(agg.refund_count) +
      ",\"reset\":" + std::to_string(agg.reset_count) +
      ",\"lastAction\":" + quote_json(agg.last_action) +
      ",\"lastTalent\":" +
      (agg.last_talent >= 0 ? std::to_string(agg.last_talent) : std::string("null")) +
      ",\"firstTs\":" + std::to_string(agg.first_ts_ms) +
      ",\"windowMs\":" + std::to_string(span_ms) + "}";
  emit_line(agg.last_ts_ms, "talents_agg", key.account, agg.name, agg.ip, agg.ua, key.map, detail,
            false);
}

void ActivityLog::emit_line(std::int64_t ts_ms, std::string_view event_name,
                            std::string_view account, std::string_view name, std::string_view ip,
                            std::string_view ua, std::string_view map,
                            std::string_view detail_json, bool include_raw_ua) {
  const auto clean_ua = sanitize_ua(ua);
  const auto parsed = parse_user_agent(clean_ua);
  const auto iso = format_utc8_iso(ts_ms);
  const auto date_str = format_utc8_date(ts_ms);
  std::string line;
  line.reserve(256 + detail_json.size() + (include_raw_ua ? clean_ua.size() : 0));
  line += "{\"ts\":";
  line += std::to_string(ts_ms);
  line += ",\"iso\":";
  line += quote_json(iso);
  line += ",\"event\":";
  line += quote_json(event_name);
  line += ",\"account\":";
  line += quote_json(account);
  line += ",\"name\":";
  line += quote_json(name);
  line += ",\"ip\":";
  line += quote_json(ip);
  line += ",\"browser\":";
  line += quote_json(parsed.browser);
  line += ",\"os\":";
  line += quote_json(parsed.os);
  if (include_raw_ua && !clean_ua.empty()) {
    line += ",\"ua\":";
    line += quote_json(clean_ua);
  }
  if (!map.empty()) {
    line += ",\"map\":";
    line += quote_json(map);
  }
  line += ",\"detail\":";
  line += detail_json.empty() ? "{}" : detail_json;
  line += '}';

  if (config_.write_files) {
    ensure_file_for_date(date_str, utc8_day_number(ts_ms));
    if (file_.is_open()) {
      file_ << line << '\n';
    }
  }
  written_lines_.fetch_add(1, std::memory_order_relaxed);
  {
    std::lock_guard lock(recent_mutex_);
    if (recent_.size() >= config_.recent_limit) recent_.pop_front();
    recent_.push_back({ts_ms, std::string(account), std::string(event_name), std::move(line)});
  }
}

void ActivityLog::ensure_file_for_date(const std::string& date_str, std::int64_t current_day) {
  if (open_date_ == date_str && file_.is_open()) return;
  if (file_.is_open()) {
    file_.flush();
    file_.close();
  }
  open_date_ = date_str;
  const std::string filename = "activity-" + date_str + ".jsonl";
  const auto full_path = config_.directory / filename;
  file_.open(full_path, std::ios::out | std::ios::app | std::ios::binary);
  {
    std::lock_guard lock(recent_mutex_);
    active_file_name_ = filename;
  }
  prune_old_files(current_day);
}

void ActivityLog::prune_old_files(std::int64_t current_day) {
  if (!config_.write_files || config_.retention_days == 0) return;
  std::error_code ec;
  const std::int64_t cutoff = current_day - static_cast<std::int64_t>(config_.retention_days);
  for (const auto& entry : std::filesystem::directory_iterator(config_.directory, ec)) {
    if (ec) break;
    if (!entry.is_regular_file(ec)) continue;
    const auto name = entry.path().filename().string();
    const auto day = parse_log_filename_day(name);
    if (day && *day < cutoff) {
      std::filesystem::remove(entry.path(), ec);
    }
  }
}

}  // namespace florr::core
