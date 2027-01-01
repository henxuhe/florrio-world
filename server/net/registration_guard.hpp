#pragma once

#include "net/http.hpp"

#include <chrono>
#include <deque>
#include <functional>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace florr::net {

class RegistrationGuard {
 public:
  using Clock = std::chrono::steady_clock;
  using Entropy = std::function<void(std::span<unsigned char>)>;
  explicit RegistrationGuard(Entropy entropy = {});
  AccountResponse challenge(Clock::time_point now = Clock::now());
  std::optional<AccountResponse> consume(std::string_view id, std::string_view answer,
                                         Clock::time_point now = Clock::now());
  std::optional<AccountResponse> check_login_allowed(std::string_view client_ip,
                                                     std::string_view username,
                                                     Clock::time_point now = Clock::now());
  void record_login_failure(std::string_view client_ip, std::string_view username,
                            Clock::time_point now = Clock::now());
  void record_login_success(std::string_view client_ip, std::string_view username);

 private:
  struct Entry {
    std::string answer;
    Clock::time_point expires{};
  };
  using FailureWindow = std::deque<Clock::time_point>;
  std::mutex mutex_;
  std::unordered_map<std::string, Entry> entries_;
  std::unordered_map<std::string, FailureWindow> pair_failures_;
  std::unordered_map<std::string, FailureWindow> user_failures_;
  std::unordered_map<std::string, FailureWindow> ip_failures_;
  Clock::time_point next_cleanup_{};
  Clock::time_point next_login_cleanup_{};
  Entropy entropy_;
  void prune(Clock::time_point now);
  void prune_login_windows(Clock::time_point now);
};

}  // namespace florr::net
