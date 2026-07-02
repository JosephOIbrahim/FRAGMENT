// verify/interop_roundtrip/hash_contract.h
//
// The C++ side of the verification contract. This must mirror
// verify/expected_hash.py EXACTLY — pure integer math, no floats anywhere.
// (Float transport can legally alter bits via denormal flushing; integers
// cannot. This is also why the M2 integrity image is R32G32B32A32_UINT.)
//
// Contract:
//   pattern: w*h*4 uint32 words, word[i] = low 32 bits of xorshift64star stream
//   hash:    FNV-1a/64 over the little-endian bytes of those words
#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>

namespace fh {

struct XorShift64Star {
  uint64_t state;
  explicit XorShift64Star(uint64_t seed)
      : state(seed != 0 ? seed : 0x9E3779B97F4A7C15ULL) {}
  uint64_t next() {
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    return state * 0x2545F4914F6CDD1DULL;
  }
};

inline std::vector<uint32_t> makePattern(uint64_t seed, uint32_t w, uint32_t h) {
  std::vector<uint32_t> words(static_cast<size_t>(w) * h * 4);
  XorShift64Star rng(seed);
  for (auto& word : words) word = static_cast<uint32_t>(rng.next() & 0xFFFFFFFFULL);
  return words;
}

// FNV-1a/64 over little-endian bytes. On little-endian hosts (x86-64) the
// in-memory layout of uint32 IS little-endian, so hashing raw bytes matches
// the Python reference; the explicit byte loop keeps it correct everywhere.
inline uint64_t fnv1a64(const std::vector<uint32_t>& words) {
  uint64_t h = 0xCBF29CE484222325ULL;
  constexpr uint64_t prime = 0x100000001B3ULL;
  for (uint32_t word : words) {
    for (int i = 0; i < 4; ++i) {
      h ^= static_cast<uint8_t>((word >> (8 * i)) & 0xFF);
      h *= prime;
    }
  }
  return h;
}

}  // namespace fh
