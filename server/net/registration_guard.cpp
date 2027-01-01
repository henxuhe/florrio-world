#include "net/registration_guard.hpp"

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

namespace florr::net {
namespace {
constexpr std::string_view alphabet = "23456789";
constexpr std::array<std::array<unsigned, 7>, 8> glyphs{{
    {14, 17, 1, 2, 4, 8, 31}, {30, 1, 1, 14, 1, 1, 30},
    {2, 6, 10, 18, 31, 2, 2}, {31, 16, 16, 30, 1, 1, 30},
    {14, 16, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
    {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 1, 14},
}};

// Raster glyphs avoid shipping the answer in SVG text, markup or image metadata.
std::string image(std::string_view answer, std::span<const unsigned char> random) {
  constexpr int width = 160, height = 52, offset = 62;
  std::vector<unsigned char> bitmap(offset + width * height, 0);
  const auto number = [&](std::size_t at, std::uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) bitmap[at + i] = (value >> (8 * i)) & 255;
  };
  bitmap[0] = 'B';
  bitmap[1] = 'M';
  number(2, static_cast<std::uint32_t>(bitmap.size()), 4);
  number(10, offset, 4);
  number(14, 40, 4);
  number(18, width, 4);
  number(22, height, 4);
  number(26, 1, 2);
  number(28, 8, 2);
  number(34, width * height, 4);
  number(46, 2, 4);
  bitmap[54] = 71;
  bitmap[55] = 69;
  bitmap[56] = 46;
  bitmap[58] = 237;
  bitmap[59] = 246;
  bitmap[60] = 242;
  std::fill(bitmap.begin() + offset, bitmap.end(), 1);
  const auto pixel = [&](int x, int y) {
    if (x >= 0 && x < width && y >= 0 && y < height)
      bitmap[offset + (height - 1 - y) * width + x] = 0;
  };
  for (std::size_t i = 0; i < answer.size(); ++i) {
    const auto& glyph = glyphs[alphabet.find(answer[i])];
    const int x = 10 + static_cast<int>(i) * 29 + random[i * 3] % 5;
    const int y = 10 + random[i * 3 + 1] % 8;
    const int skew = static_cast<int>(random[i * 3 + 2] % 3) - 1;
    for (int row = 0; row < 7; ++row)
      for (int col = 0; col < 5; ++col)
        if (glyph[row] & (1U << (4 - col)))
          for (int dy = 0; dy < 4; ++dy)
            for (int dx = 0; dx < 3; ++dx)
              pixel(x + col * 3 + dx + skew * row / 2, y + row * 4 + dy);
  }
  for (std::size_t i = 16; i + 1 < random.size(); i += 2)
    pixel(random[i] % width, random[i + 1] % height);
  std::string encoded(4 * ((bitmap.size() + 2) / 3) + 1, '\0');
  const auto length = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(encoded.data()),
                                     bitmap.data(), static_cast<int>(bitmap.size()));
  encoded.resize(static_cast<std::size_t>(length));
  return "data:image/bmp;base64," + encoded;
}
}  // namespace

RegistrationGuard::RegistrationGuard(Entropy entropy) : entropy_(std::move(entropy)) {
  if (!entropy_) entropy_ = [](std::span<unsigned char> bytes) {
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
      throw std::runtime_error("CAPTCHA generation failed");
  };
}

void RegistrationGuard::prune(Clock::time_point now) {
  if (now < next_cleanup_) return;
  std::erase_if(entries_, [now](const auto& pair) {
    return now >= pair.second.expires;
  });
  next_cleanup_ = now + std::chrono::seconds(10);
}

AccountResponse RegistrationGuard::challenge(Clock::time_point now) {
  std::lock_guard lock(mutex_);
  prune(now);
  if (entries_.size() >= 16384) return error(503, "account-unavailable");
  std::array<unsigned char, 256> random{};
  entropy_(random);
  constexpr char hex[] = "0123456789abcdef";
  std::string id;
  id.reserve(64);
  for (std::size_t i = 0; i < 32; ++i) {
    id += hex[random[i] >> 4];
    id += hex[random[i] & 15];
  }
  Entry entry;
  for (std::size_t i = 32; i < 37; ++i) entry.answer += alphabet[random[i] % alphabet.size()];
  entry.expires = now + std::chrono::minutes(5);
  AccountResponse response{200, "{\"id\":" + core::quote_json(id) +
                   ",\"image\":" + core::quote_json(image(entry.answer, std::span(random).subspan(37))) +
                   ",\"expiresIn\":300}"};
  if (!entries_.emplace(std::move(id), std::move(entry)).second)
    return error(503, "account-unavailable");
  return response;
}

std::optional<AccountResponse> RegistrationGuard::consume(std::string_view id,
                                                          std::string_view answer,
                                                          Clock::time_point now) {
  std::lock_guard lock(mutex_);
  prune(now);
  const auto found = entries_.find(std::string(id));
  if (found == entries_.end()) return error(400, "invalid-captcha");
  const bool valid = now < found->second.expires && answer == found->second.answer;
  // Consume under the lock, even on failure, so concurrent requests cannot replay it.
  entries_.erase(found);
  if (!valid) return error(400, "invalid-captcha");
  return std::nullopt;
}

namespace {
constexpr auto kLoginWindow = std::chrono::minutes(10);
constexpr std::size_t kMaxPairFailures = 6;
constexpr std::size_t kMaxUserFailures = 15;
constexpr std::size_t kMaxIpFailures = 25;
constexpr std::size_t kMaxTrackedBuckets = 16384;

std::string normalize_key(std::string_view raw, bool lowercase) {
  std::string out;
  const std::size_t limit = std::min<std::size_t>(raw.size(), 64);
  out.reserve(limit);
  for (std::size_t i = 0; i < limit; ++i) {
    unsigned char ch = static_cast<unsigned char>(raw[i]);
    if (lowercase && ch >= 'A' && ch <= 'Z') ch = static_cast<unsigned char>(ch - 'A' + 'a');
    out.push_back(static_cast<char>(ch));
  }
  return out;
}

void trim_window(std::deque<RegistrationGuard::Clock::time_point>& stamps,
                 RegistrationGuard::Clock::time_point now) {
  while (!stamps.empty() && now - stamps.front() >= kLoginWindow) {
    stamps.pop_front();
  }
}

std::int64_t retry_after_seconds(const std::deque<RegistrationGuard::Clock::time_point>& stamps,
                                 RegistrationGuard::Clock::time_point now) {
  if (stamps.empty()) return 1;
  const auto remaining =
      std::chrono::duration_cast<std::chrono::seconds>(kLoginWindow - (now - stamps.front()))
          .count();
  return std::max<std::int64_t>(1, remaining + 1);
}
}  // namespace

void RegistrationGuard::prune_login_windows(Clock::time_point now) {
  if (now < next_login_cleanup_) return;
  auto sweep = [now](std::unordered_map<std::string, FailureWindow>& buckets) {
    for (auto it = buckets.begin(); it != buckets.end();) {
      trim_window(it->second, now);
      if (it->second.empty()) {
        it = buckets.erase(it);
      } else {
        ++it;
      }
    }
  };
  sweep(pair_failures_);
  sweep(user_failures_);
  sweep(ip_failures_);
  next_login_cleanup_ = now + std::chrono::seconds(30);
}

std::optional<AccountResponse> RegistrationGuard::check_login_allowed(std::string_view client_ip,
                                                                      std::string_view username,
                                                                      Clock::time_point now) {
  std::lock_guard lock(mutex_);
  prune_login_windows(now);
  const auto ip = normalize_key(client_ip, false);
  const auto user = normalize_key(username, true);
  std::int64_t retry_after = 0;
  auto check_bucket = [&](std::unordered_map<std::string, FailureWindow>& buckets,
                          const std::string& key, std::size_t limit) {
    if (key.empty()) return;
    const auto it = buckets.find(key);
    if (it == buckets.end()) return;
    trim_window(it->second, now);
    if (it->second.empty()) {
      buckets.erase(it);
      return;
    }
    if (it->second.size() >= limit) {
      retry_after = std::max(retry_after, retry_after_seconds(it->second, now));
    }
  };
  if (!ip.empty() && !user.empty()) {
    check_bucket(pair_failures_, ip + '\x1f' + user, kMaxPairFailures);
  }
  check_bucket(user_failures_, user, kMaxUserFailures);
  check_bucket(ip_failures_, ip, kMaxIpFailures);
  if (retry_after > 0) {
    return AccountResponse{429, "{\"error\":\"too-many-requests\",\"retryAfter\":" +
                                    std::to_string(retry_after) + "}"};
  }
  return std::nullopt;
}

void RegistrationGuard::record_login_failure(std::string_view client_ip, std::string_view username,
                                             Clock::time_point now) {
  std::lock_guard lock(mutex_);
  prune_login_windows(now);
  const auto ip = normalize_key(client_ip, false);
  const auto user = normalize_key(username, true);
  auto push_bucket = [&](std::unordered_map<std::string, FailureWindow>& buckets,
                         const std::string& key, std::size_t cap) {
    if (key.empty()) return;
    auto it = buckets.find(key);
    if (it == buckets.end()) {
      if (buckets.size() >= kMaxTrackedBuckets) return;
      it = buckets.emplace(key, FailureWindow{}).first;
    }
    trim_window(it->second, now);
    if (it->second.size() >= cap * 2) {
      it->second.pop_front();
    }
    it->second.push_back(now);
  };
  if (!ip.empty() && !user.empty()) {
    push_bucket(pair_failures_, ip + '\x1f' + user, kMaxPairFailures);
  }
  push_bucket(user_failures_, user, kMaxUserFailures);
  push_bucket(ip_failures_, ip, kMaxIpFailures);
}

void RegistrationGuard::record_login_success(std::string_view client_ip,
                                             std::string_view username) {
  std::lock_guard lock(mutex_);
  const auto ip = normalize_key(client_ip, false);
  const auto user = normalize_key(username, true);
  if (!ip.empty() && !user.empty()) {
    pair_failures_.erase(ip + '\x1f' + user);
  }
}
}  // namespace florr::net
