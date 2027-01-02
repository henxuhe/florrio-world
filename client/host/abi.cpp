// Minimal host ABI trial for the reconstructed client.
//
// This module only proves that the C++20 -> wasm32 toolchain, the exported
// function ABI, the linear memory view and a Wasm -> JS import call work with
// the frozen original client's host conventions. It does not contain client
// gameplay, UI, protocol or rendering logic.

#include <cstdint>
#include <cstdlib>

#if defined(__wasm__)
extern "C" __attribute__((import_module("env"), import_name("host_echo")))
std::uint32_t host_echo(std::uint32_t value);
#else
// Native builds (local g++ checks) use the same deterministic echo as the JS ABI test.
extern "C" std::uint32_t host_echo(std::uint32_t value) { return value ^ 0x5A5A5A5Au; }
#endif

extern "C" {

std::uint32_t client_abi_version() { return 1u; }

void* client_alloc(std::uint32_t bytes) { return std::malloc(bytes); }

void client_free(void* pointer) { std::free(pointer); }

std::uint32_t client_roundtrip(std::uint32_t value) {
  return host_echo(value) ^ 0xA5A5A5A5u;
}

}  // extern "C"
