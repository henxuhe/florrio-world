// Native tests for the content extension C ABI (client/host/content_api.h).

#include "content_api.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace {

int checks = 0;
int failures = 0;

#define CHECK(condition, label)                                             \
  do {                                                                      \
    ++checks;                                                               \
    if (!(condition)) {                                                     \
      ++failures;                                                           \
      std::printf("FAIL %s (line %d): %s\n", label, __LINE__, #condition); \
    }                                                                       \
  } while (0)

void test_rarity_api() {
  CHECK(florr_content_custom_rarity_count() == 0, "no custom rarities initially");
  CHECK(florr_content_rarity_color(0) == 0x7EEF6Du, "built-in common color");
  CHECK(florr_content_rarity_color(9) == 0x555555u, "built-in unique color");
  CHECK(florr_content_rarity_color(10) == 0xFFFFFFFFu, "unknown rarity color");

  CHECK(florr_content_add_rarity(10, "cosmic", "Cosmic", 0x123456u) == 1,
        "register custom rarity 10");
  CHECK(florr_content_custom_rarity_count() == 1, "custom rarity counted");
  CHECK(florr_content_rarity_color(10) == 0x123456u, "custom rarity color");
  CHECK(florr_content_rarity_color(0) == 0x7EEF6Du, "built-in still resolves");

  std::uint32_t color = 0;
  const char* key = nullptr;
  const char* name = nullptr;
  CHECK(florr_content_rarity_info(0, &color, &key, &name) == 1, "built-in rarity info");
  CHECK(color == 0x7EEF6Du && std::string(key) == "common" && std::string(name) == "Common",
        "built-in rarity info fields");
  CHECK(florr_content_rarity_info(10, &color, &key, &name) == 1, "custom rarity info");
  CHECK(color == 0x123456u && std::string(key) == "cosmic" && std::string(name) == "Cosmic",
        "custom rarity info fields");
  CHECK(florr_content_rarity_info(200, nullptr, nullptr, nullptr) == 0,
        "unknown rarity info returns 0");

  CHECK(florr_content_add_rarity(10, "other", "Other", 0) == 0, "duplicate id rejected");
  CHECK(florr_content_add_rarity(11, "cosmic", "Cosmic2", 0) == 0, "duplicate key rejected");
  CHECK(florr_content_add_rarity(11, "other2", "Cosmic", 0) == 0, "duplicate name rejected");
  CHECK(florr_content_add_rarity(0, "common2", "Common2", 0) == 0, "built-in id rejected");
  CHECK(florr_content_add_rarity(11, nullptr, "Name", 0) == 0, "null key rejected");
  CHECK(florr_content_add_rarity(11, "key", nullptr, 0) == 0, "null name rejected");
  CHECK(florr_content_add_rarity(11, "", "Name", 0) == 0, "empty key rejected");
  CHECK(florr_content_add_rarity(11, "key", "", 0) == 0, "empty name rejected");
  const std::string long_text(32, 'x');
  CHECK(florr_content_add_rarity(11, long_text.c_str(), "Name", 0) == 0,
        "over-long key rejected");
  CHECK(florr_content_add_rarity(11, "key", long_text.c_str(), 0) == 0,
        "over-long name rejected");

  for (std::uint8_t id = 11; id <= 25; ++id) {
    const std::string key = "r" + std::to_string(id);
    const std::string name = "R" + std::to_string(id);
    CHECK(florr_content_add_rarity(id, key.c_str(), name.c_str(), 0) == 1,
          "fill custom rarity capacity");
  }
  CHECK(florr_content_custom_rarity_count() == 16, "custom rarity table is full");
  CHECK(florr_content_add_rarity(26, "overflow", "Overflow", 0) == 0,
        "full custom rarity table rejects");
  CHECK(florr_content_rarity_color(26) == 0xFFFFFFFFu, "rejected rarity not resolvable");
}

void test_petal_api() {
  CHECK(florr_content_custom_petal_count() == 0, "no custom petals initially");
  CHECK(florr_content_add_petal(119, "new_petal", "New Petal", 100.0f, 10.0f, 500u,
                                20.0f) == 1,
        "register custom petal 119");
  CHECK(florr_content_custom_petal_count() == 1, "custom petal counted");

  const char* sid = nullptr;
  const char* name = nullptr;
  float health = 0.0f;
  float damage = 0.0f;
  std::uint32_t reload_ms = 0;
  float radius = 0.0f;
  CHECK(florr_content_petal_info(1, &sid, &name, &health, &damage, &reload_ms,
                                 &radius) == 1,
        "built-in petal info");
  CHECK(std::string(sid) == "basic" && std::string(name) == "Basic" && health == 10.0f &&
            damage == 10.0f && reload_ms == 2500u && radius == 10.0f,
        "built-in petal info fields");
  CHECK(florr_content_petal_info(119, &sid, &name, &health, &damage, &reload_ms,
                                 &radius) == 1,
        "custom petal info");
  CHECK(std::string(sid) == "new_petal" && std::string(name) == "New Petal" &&
            health == 100.0f && damage == 10.0f && reload_ms == 500u && radius == 20.0f,
        "custom petal info fields");
  CHECK(florr_content_petal_info(1, nullptr, nullptr, nullptr, nullptr, nullptr,
                                 nullptr) == 1,
        "petal info allows null out pointers");
  CHECK(florr_content_petal_info(500, nullptr, nullptr, nullptr, nullptr, nullptr,
                                 nullptr) == 0,
        "unknown petal info returns 0");
  CHECK(florr_content_add_petal(119, "dup", "Dup", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "duplicate petal id rejected");
  CHECK(florr_content_add_petal(120, "new_petal", "Other", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "duplicate sid rejected");
  CHECK(florr_content_add_petal(118, "builtin", "Builtin", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "built-in petal id rejected");
  CHECK(florr_content_add_petal(120, nullptr, "Name", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "null sid rejected");
  CHECK(florr_content_add_petal(120, "sid", nullptr, 1.0f, 1.0f, 0u, 1.0f) == 0,
        "null name rejected");
  CHECK(florr_content_add_petal(120, "", "Name", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "empty sid rejected");
  CHECK(florr_content_add_petal(120, "sid", "", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "empty name rejected");
  CHECK(florr_content_add_petal(120, "sid", "Name", -1.0f, 1.0f, 0u, 1.0f) == 0,
        "negative health rejected");
  CHECK(florr_content_add_petal(120, "sid", "Name", 1.0f, -1.0f, 0u, 1.0f) == 0,
        "negative damage rejected");
  CHECK(florr_content_add_petal(120, "sid", "Name", 1.0f, 1.0f, 0u, -1.0f) == 0,
        "negative radius rejected");
  const float nan = 0.0f / 0.0f;
  CHECK(florr_content_add_petal(120, "sid", "Name", nan, 1.0f, 0u, 1.0f) == 0,
        "non-finite health rejected");
  const std::string long_text(32, 'y');
  CHECK(florr_content_add_petal(120, long_text.c_str(), "Name", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "over-long sid rejected");
  CHECK(florr_content_add_petal(120, "sid", long_text.c_str(), 1.0f, 1.0f, 0u, 1.0f) == 0,
        "over-long name rejected");

  for (std::uint16_t id = 120; id <= 150; ++id) {
    const std::string sid = "p" + std::to_string(id);
    const std::string name = "P" + std::to_string(id);
    CHECK(florr_content_add_petal(id, sid.c_str(), name.c_str(), 1.0f, 1.0f, 100u, 5.0f) == 1,
          "fill custom petal capacity");
  }
  CHECK(florr_content_custom_petal_count() == 32, "custom petal table is full");
  CHECK(florr_content_add_petal(151, "overflow", "Overflow", 1.0f, 1.0f, 0u, 1.0f) == 0,
        "full custom petal table rejects");
}

}  // namespace

int main() {
  test_rarity_api();
  test_petal_api();
  std::printf("content api test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
