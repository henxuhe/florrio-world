// Native unit test for client/world/snapshot_decoder.hpp.
//
// Builds world_snapshot frames by hand using the wire rules documented in
// docs/protocol/projection.md and checks the structural decoder. This is a
// test of the decoder against the specification, not a live capture test.

#include "snapshot_decoder.hpp"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {

using florr::client::wire::rotl32;
using namespace florr::client::world;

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

struct Writer {
  std::vector<std::uint8_t> bytes;

  void u8(std::uint8_t value) { bytes.push_back(value); }
  void u16(std::uint16_t value) {
    bytes.push_back(static_cast<std::uint8_t>(value & 0xff));
    bytes.push_back(static_cast<std::uint8_t>(value >> 8));
  }
  void raw_u32(std::uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
  }
  void typed_u32(std::uint32_t value) { raw_u32(rotl32(value, 17)); }
  void f32(float value) { raw_u32(std::bit_cast<std::uint32_t>(value)); }
  void varuint(std::uint32_t value) {
    while (value >= 0x80) {
      bytes.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
      value >>= 7;
    }
    bytes.push_back(static_cast<std::uint8_t>(value));
  }
  void varuint64(std::uint64_t value) {
    while (value >= 0x80) {
      bytes.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
      value >>= 7;
    }
    bytes.push_back(static_cast<std::uint8_t>(value));
  }
  void append(const std::vector<std::uint8_t>& other) {
    bytes.insert(bytes.end(), other.begin(), other.end());
  }
};

std::vector<std::uint8_t> make_frame(std::uint32_t epoch, std::uint32_t tick,
                                     std::uint32_t input_ack,
                                     const std::vector<std::uint8_t>& block) {
  Writer frame;
  frame.u8(1);
  frame.varuint(epoch);
  frame.varuint(tick);
  frame.varuint(input_ack);
  frame.varuint(static_cast<std::uint32_t>(block.size()));
  frame.append(block);
  frame.u8(0xaa);
  frame.u8(0xbb);
  frame.varuint(0);
  frame.u8(0);
  frame.u8(0);
  frame.varuint(0);
  return frame.bytes;
}

std::vector<std::uint8_t> empty_block() {
  Writer block;
  block.varuint(0);
  block.u8(0);
  block.u8(0);
  block.typed_u32(0);
  return block.bytes;
}

std::vector<std::uint8_t> sparse_block() {
  Writer block;
  block.varuint(1);
  block.u8(0);
  block.typed_u32(1234);
  block.u8(0);
  block.typed_u32(5);
  block.u8(203);
  block.varuint(1);  // empty component list
  block.varuint(0);   // field 1: (1 - 0) ^ 1
  block.u8(200);
  block.varuint(18);  // field 20: (20 - 1) ^ 1
  block.f32(3.5f);
  block.varuint(1);  // end of fields
  block.typed_u32(0);
  return block.bytes;
}

std::vector<std::uint8_t> full_block() {
  Writer block;
  block.varuint(0);
  block.u8(0);
  block.u8(0);
  block.typed_u32(7);
  block.u8(202);  // sparse header 203 ^ full 1
  block.varuint(5);  // component 4: (4 - 0) ^ 1
  block.varuint(2);  // component 7: (7 - 4) ^ 1
  block.varuint(1);  // end of components
  block.u8(0);       // radius flags
  block.f32(10.0f);  // radius
  block.f32(1.5f);   // x
  block.f32(-2.5f);  // y
  block.typed_u32(0);  // parent
  block.u16(123);    // angle
  block.typed_u32(0);
  return block.bytes;
}

std::vector<std::uint8_t> complex_block() {
  Writer block;
  block.varuint(0);
  block.u8(0);
  block.u8(0);
  block.typed_u32(9);
  block.u8(203);
  block.varuint(1);  // empty components
  // field 14 equipment: (14 - 0) ^ 1 = 15
  block.varuint(15);
  block.varuint(0);  // slot 1 tag: (1 - 0) ^ 1
  block.varuint(3);  // type
  block.u8(5);       // rarity
  block.varuint(1);  // end of slots
  // field 34 loot_descriptor: (34 - 14) ^ 1 = 21
  block.varuint(21);
  block.varuint(0);  // variant 0
  block.varuint(7);  // type
  block.u8(2);       // rarity
  // field 56 status_labels: (56 - 34) ^ 1 = 23
  block.varuint(23);
  block.varuint(0);  // slot 1 tag
  block.u8(1);       // present
  block.varuint(2);  // variant 2 (talent)
  block.varuint(4);  // talent
  block.u8(50);      // progress
  block.varuint(9);  // number
  block.varuint(1);  // end of labels
  // field 117 unique_cooldowns: (117 - 56) ^ 1 = 60
  block.varuint(60);
  block.varuint(0);  // slot 1 tag
  block.varuint64(1000);
  block.varuint(1);  // end of cooldowns
  block.varuint(1);  // end of fields
  block.typed_u32(0);
  return block.bytes;
}

void test_empty_snapshot() {
  const auto frame = make_frame(7, 42, 3, empty_block());
  WorldSnapshot snapshot;
  CHECK(decode_world_snapshot(frame, snapshot), "empty snapshot decodes");
  CHECK(snapshot.epoch == 7, "epoch");
  CHECK(snapshot.tick == 42, "tick");
  CHECK(snapshot.input_ack == 3, "input ack");
  CHECK(snapshot.block_bytes == 7, "block bytes");
  CHECK(snapshot.deleted.empty(), "no deletions");
  CHECK(snapshot.entities.empty(), "no entities");
  CHECK(snapshot.trailer.size() == 2, "trailer size");
  CHECK(snapshot.commands.size() == 4, "commands span size");
}

void test_deletion_and_sparse_entity() {
  const auto frame = make_frame(1, 2, 3, sparse_block());
  WorldSnapshot snapshot;
  CHECK(decode_world_snapshot(frame, snapshot), "sparse snapshot decodes");
  CHECK(snapshot.deleted.size() == 1 && snapshot.deleted[0] == 1234, "deletion handle");
  CHECK(snapshot.entities.size() == 1, "one entity");
  if (snapshot.entities.size() == 1) {
    const auto& entity = snapshot.entities[0];
    CHECK(entity.handle == 5, "entity handle");
    CHECK(entity.header == 0, "sparse header");
    CHECK(!entity.full && !entity.arriving, "sparse flags");
    CHECK(entity.components.empty(), "no components");
    CHECK(entity.geometry.empty(), "no geometry");
    CHECK(entity.fields.size() == 2, "two fields");
    if (entity.fields.size() == 2) {
      CHECK(entity.fields[0].id == 1 && entity.fields[0].type == FieldType::u8,
            "health field type");
      CHECK(entity.fields[0].payload.size() == 1 && entity.fields[0].payload[0] == 200,
            "health payload");
      CHECK(entity.fields[1].id == 20 && entity.fields[1].type == FieldType::f32,
            "radius field type");
      CHECK(entity.fields[1].payload.size() == 4, "radius payload size");
    }
    CHECK(entity.raw.size() == 10, "sparse record size");
  }
}

void test_full_entity() {
  const auto frame = make_frame(1, 2, 3, full_block());
  WorldSnapshot snapshot;
  CHECK(decode_world_snapshot(frame, snapshot), "full snapshot decodes");
  CHECK(snapshot.entities.size() == 1, "one full entity");
  if (snapshot.entities.size() == 1) {
    const auto& entity = snapshot.entities[0];
    CHECK(entity.handle == 7, "full handle");
    CHECK(entity.header == 1, "full header");
    CHECK(entity.full, "full flag");
    CHECK(!entity.arriving, "not arriving");
    CHECK(entity.components.size() == 2 && entity.components[0] == 4 &&
              entity.components[1] == 7,
          "full components");
    CHECK(entity.geometry.size() == 19, "full geometry size");
    CHECK(entity.fields.empty(), "no sparse fields");
    CHECK(entity.raw.size() == 1 + 3 + 19, "full record size");
  }
}

void test_complex_fields() {
  const auto frame = make_frame(1, 2, 3, complex_block());
  WorldSnapshot snapshot;
  CHECK(decode_world_snapshot(frame, snapshot), "complex snapshot decodes");
  CHECK(snapshot.entities.size() == 1, "one complex entity");
  if (snapshot.entities.size() == 1) {
    const auto& fields = snapshot.entities[0].fields;
    CHECK(fields.size() == 4, "four complex fields");
    if (fields.size() == 4) {
      CHECK(fields[0].id == 14 && fields[0].type == FieldType::equipment, "equipment field");
      CHECK(fields[1].id == 34 && fields[1].type == FieldType::loot_descriptor,
            "loot descriptor field");
      CHECK(fields[2].id == 56 && fields[2].type == FieldType::status_labels,
            "status labels field");
      CHECK(fields[3].id == 117 && fields[3].type == FieldType::unique_cooldowns,
            "unique cooldowns field");
      CHECK(fields[0].payload.size() == 4, "equipment payload size");
      CHECK(fields[1].payload.size() == 3, "loot descriptor payload size");
      CHECK(fields[2].payload.size() == 7, "status labels payload size");
      CHECK(fields[3].payload.size() == 4, "unique cooldowns payload size");
    }
  }
}

void test_rejections() {
  // Bad opcode.
  auto frame = make_frame(1, 2, 3, empty_block());
  frame[0] = 2;
  WorldSnapshot snapshot;
  CHECK(!decode_world_snapshot(frame, snapshot), "reject bad opcode");

  // Truncated frame: drop the trailer and commands.
  frame = make_frame(1, 2, 3, empty_block());
  frame.resize(frame.size() - 7);
  CHECK(!decode_world_snapshot(frame, snapshot), "reject truncated frame");

  // Unknown sparse field id 120: tag = (120 - 0) ^ 1 = 121.
  Writer block;
  block.varuint(0);
  block.u8(0);
  block.u8(0);
  block.typed_u32(11);
  block.u8(203);
  block.varuint(1);
  block.varuint(121);
  block.u8(0);
  block.varuint(1);
  block.typed_u32(0);
  frame = make_frame(1, 2, 3, block.bytes);
  CHECK(!decode_world_snapshot(frame, snapshot), "reject unknown sparse field");

  // Full entity with components {4, 8}: tag 5, tag 5, terminator 1.
  Writer bad_full;
  bad_full.varuint(0);
  bad_full.u8(0);
  bad_full.u8(0);
  bad_full.typed_u32(12);
  bad_full.u8(202);
  bad_full.varuint(5);
  bad_full.varuint(5);
  bad_full.varuint(1);
  bad_full.typed_u32(0);
  frame = make_frame(1, 2, 3, bad_full.bytes);
  CHECK(!decode_world_snapshot(frame, snapshot), "reject unexpected full components");

  // Extra byte after zero handle: block does not end exactly.
  Writer trailing;
  trailing.varuint(0);
  trailing.u8(0);
  trailing.u8(0);
  trailing.typed_u32(0);
  trailing.u8(0);
  frame = make_frame(1, 2, 3, trailing.bytes);
  CHECK(!decode_world_snapshot(frame, snapshot), "reject trailing block byte");
}

}  // namespace

int main() {
  test_empty_snapshot();
  test_deletion_and_sparse_entity();
  test_full_entity();
  test_complex_fields();
  test_rejections();
  std::printf("snapshot decoder test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
