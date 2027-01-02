// Native unit test for the generated client content data layer.
//
// Verifies the generated rarity/petal tables against the frozen catalog and
// exercises the custom-rarity / custom-petal extension points that new content
// will use before any rendering or wire work exists.

#include "petal_catalog.hpp"
#include "rarity_table.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <string_view>

namespace {

using namespace florr::client::content;

int checks = 0;
int failures = 0;

#define CHECK(condition, message)                                              \
  do {                                                                         \
    ++checks;                                                                  \
    if (!(condition)) {                                                        \
      ++failures;                                                              \
      std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, message);           \
    }                                                                          \
  } while (0)

void test_rarity_table() {
  CHECK(rarity_count == 10, "ten built-in rarities");
  const char* keys[] = {"common", "unusual", "rare", "epic", "legendary",
                        "mythic", "ultra", "super", "eternal", "unique"};
  const std::uint32_t colors[] = {0x7EEF6Du, 0xFFE65Du, 0x4D52E3u, 0x861FDEu, 0xDE1F1Fu,
                                  0x1FDBDEu, 0xFF2B75u, 0x2BFFA3u, 0xEEEEEEu, 0x555555u};
  for (std::size_t i = 0; i < rarity_count; ++i) {
    const RarityInfo& r = rarity_table[i];
    CHECK(r.id == i, "rarity ids are dense and ordered");
    CHECK(r.key == keys[i], "rarity key matches catalog order");
    CHECK(!r.name.empty(), "rarity name is populated");
    CHECK(!r.article.empty(), "rarity article is populated");
    CHECK(!r.article_upper.empty(), "rarity upper article is populated");
    CHECK(r.color == colors[i], "rarity color matches base.txt");
    CHECK(rarity_for_id(static_cast<std::uint8_t>(i)) == &r, "rarity_for_id finds the row");
  }
  CHECK(rarity_for_id(10) == nullptr, "unknown rarity id returns null");
  CHECK(rarity_for_id(255) == nullptr, "out-of-range rarity id returns null");
  CHECK(rarity_for_key("epic") == &rarity_table[3], "rarity_for_key finds epic");
  CHECK(rarity_for_key("nope") == nullptr, "unknown rarity key returns null");
}

void test_rarity_registry() {
  RarityRegistry registry;
  RarityInfo out{};
  CHECK(registry.find(0, out) && out.name == "Common", "registry finds built-in rarity");
  CHECK(registry.custom_count() == 0, "new registry has no custom rarities");
  CHECK(registry.add(10, "cosmic", "Cosmic", 0x123456u), "register custom rarity 10");
  CHECK(registry.custom_count() == 1, "custom rarity counted");
  CHECK(registry.find(10, out), "registry finds custom rarity");
  CHECK(out.id == 10, "custom rarity id");
  CHECK(out.key == "cosmic", "custom rarity key");
  CHECK(out.name == "Cosmic", "custom rarity name");
  CHECK(out.article == "a" && out.article_upper == "A", "custom rarity article defaults");
  CHECK(out.color == 0x123456u, "custom rarity color");
  CHECK(!registry.add(10, "other", "Other", 0), "duplicate custom id rejected");
  CHECK(!registry.add(11, "cosmic", "Cosmic2", 0), "duplicate custom key rejected");
  CHECK(!registry.add(11, "other2", "Cosmic", 0), "duplicate custom name rejected");
  CHECK(!registry.add(0, "common2", "Common2", 0), "built-in id cannot be re-registered");
  CHECK(!registry.add(11, "", "Name", 0), "empty key rejected");
  CHECK(!registry.add(11, "key", "", 0), "empty name rejected");
  const std::string long_text(32, 'x');
  CHECK(!registry.add(11, long_text, "Name", 0), "over-long key rejected");
  CHECK(!registry.add(11, "key", long_text, 0), "over-long name rejected");
  for (std::uint8_t id = 11; id <= 25; ++id) {
    const std::string key = "r" + std::to_string(id);
    const std::string name = "R" + std::to_string(id);
    CHECK(registry.add(id, key, name, 0), "fill custom rarity capacity");
  }
  CHECK(registry.custom_count() == max_custom_rarities, "custom rarity table is full");
  CHECK(!registry.add(26, "overflow", "Overflow", 0), "full custom rarity table rejects");
  CHECK(registry.find(0, out) && out.name == "Common", "built-ins still resolve after fill");
  CHECK(!registry.find(26, out), "rejected rarity is not findable");
}

void test_petal_table() {
  CHECK(petal_count == 118, "118 built-in petals");
  CHECK(petal_table[0].id == 1 && petal_table[0].sid == "basic", "first petal is basic");
  CHECK(petal_table[petal_count - 1].id == 118, "last petal id is 118");
  for (std::size_t i = 0; i < petal_count; ++i) {
    const PetalInfo& p = petal_table[i];
    CHECK(p.id == i + 1, "petal ids are dense and ordered");
    CHECK(!p.sid.empty() && !p.name.empty(), "petal sid and name are populated");
    CHECK(petal_for_id(p.id) == &p, "petal_for_id finds the row");
    CHECK(petal_for_sid(p.sid) == &p, "petal_for_sid finds the row");
    CHECK(std::isfinite(p.health) && p.health >= 0.0f, "petal health is finite and non-negative");
    CHECK(std::isfinite(p.damage) && p.damage >= 0.0f, "petal damage is finite and non-negative");
    CHECK(std::isfinite(p.radius) && p.radius >= 0.0f, "petal radius is finite and non-negative");
    CHECK(p.reload_ms <= 256000u, "petal reload is within catalog range");
    if (i > 0) CHECK(petal_table[i - 1].id < p.id, "petal ids strictly increase");
  }
  CHECK(petal_for_id(0) == nullptr, "unknown petal id 0 returns null");
  CHECK(petal_for_id(119) == nullptr, "unknown petal id 119 returns null");
  CHECK(petal_for_sid("does-not-exist") == nullptr, "unknown petal sid returns null");
}

void test_petal_registry() {
  PetalRegistry registry;
  PetalInfo out{};
  CHECK(registry.find(1, out) && out.sid == "basic", "registry finds built-in petal");
  CHECK(registry.custom_count() == 0, "new registry has no custom petals");
  CHECK(registry.add(119, "new_petal", "New Petal", 100.0f, 10.0f, 500u, 20.0f),
        "register custom petal 119");
  CHECK(registry.custom_count() == 1, "custom petal counted");
  CHECK(registry.find(119, out), "registry finds custom petal");
  CHECK(out.id == 119, "custom petal id");
  CHECK(out.sid == "new_petal", "custom petal sid");
  CHECK(out.name == "New Petal", "custom petal name");
  CHECK(out.health == 100.0f && out.damage == 10.0f && out.radius == 20.0f && out.reload_ms == 500u,
        "custom petal stats");
  CHECK(!registry.add(119, "other", "Other", 1, 1, 1, 1), "duplicate custom petal id rejected");
  CHECK(!registry.add(120, "new_petal", "Other", 1, 1, 1, 1), "duplicate custom petal sid rejected");
  CHECK(!registry.add(120, "other2", "New Petal", 1, 1, 1, 1), "duplicate custom petal name rejected");
  CHECK(!registry.add(118, "other3", "Other3", 1, 1, 1, 1), "built-in petal id rejected");
  CHECK(!registry.add(0, "other4", "Other4", 1, 1, 1, 1), "petal id 0 rejected");
  CHECK(!registry.add(120, "", "Name", 1, 1, 1, 1), "empty petal sid rejected");
  CHECK(!registry.add(120, "sid", "", 1, 1, 1, 1), "empty petal name rejected");
  const std::string long_text(32, 'x');
  CHECK(!registry.add(120, long_text, "Name", 1, 1, 1, 1), "over-long petal sid rejected");
  CHECK(!registry.add(120, "sid", long_text, 1, 1, 1, 1), "over-long petal name rejected");
  CHECK(!registry.add(120, "sid", "Name", -1.0f, 1, 1, 1), "negative health rejected");
  CHECK(!registry.add(120, "sid", "Name", 1, -1.0f, 1, 1), "negative damage rejected");
  CHECK(!registry.add(120, "sid", "Name", 1, 1, 1, -1.0f), "negative radius rejected");
  const float nan = std::numeric_limits<float>::quiet_NaN();
  CHECK(!registry.add(120, "sid", "Name", nan, 1, 1, 1), "NaN health rejected");
  CHECK(!registry.add(120, "sid", "Name", 1, nan, 1, 1), "NaN damage rejected");
  CHECK(!registry.add(120, "sid", "Name", 1, 1, 1, nan), "NaN radius rejected");
  for (std::uint16_t id = 120; id <= 150; ++id) {
    const std::string sid = "p" + std::to_string(id);
    const std::string name = "P" + std::to_string(id);
    CHECK(registry.add(id, sid, name, 1.0f, 1.0f, 1u, 1.0f), "fill custom petal capacity");
  }
  CHECK(registry.custom_count() == max_custom_petals, "custom petal table is full");
  CHECK(!registry.add(151, "overflow", "Overflow", 1, 1, 1, 1), "full custom petal table rejects");
  CHECK(registry.find(1, out) && out.sid == "basic", "built-ins still resolve after fill");
  CHECK(!registry.find(151, out), "rejected petal is not findable");
}

}  // namespace

int main() {
  test_rarity_table();
  test_rarity_registry();
  test_petal_table();
  test_petal_registry();
  std::printf("content data layer test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
