#include <cassert>
#include <cstdint>
#include <cstdio>

extern "C" {
std::uint32_t client_abi_version();
void* client_alloc(std::uint32_t bytes);
void client_free(void* pointer);
std::uint32_t client_roundtrip(std::uint32_t value);
}

int main() {
  assert(client_abi_version() == 1u);
  assert(client_roundtrip(0x12345678u) == ((0x12345678u ^ 0x5A5A5A5Au) ^ 0xA5A5A5A5u));

  void* pointer = client_alloc(16);
  assert(pointer != nullptr);
  auto* bytes = static_cast<unsigned char*>(pointer);
  for (int i = 0; i < 16; ++i) bytes[i] = static_cast<unsigned char>(i * 17);
  for (int i = 0; i < 16; ++i) assert(bytes[i] == static_cast<unsigned char>(i * 17));
  client_free(pointer);

  std::puts("native abi ok");
  return 0;
}
