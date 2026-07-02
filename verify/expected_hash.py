#!/usr/bin/env python3
"""expected_hash.py — the independent verification reference.

The orchestrator injects a random seed (nonce) at check time. This script
computes the hash the GPU round-trip binary MUST print. Because the binary's
author (the Generator agent) never knows the seed at commit time, printing a
hardcoded sentinel cannot pass — the only way through is to actually move the
bytes: upload the pattern, export the handle, import it elsewhere, read it
back, hash what came OUT.

Contract (mirrored EXACTLY in verify/interop_roundtrip/main.cpp):
  - Pattern: w*h*4 uint32 words, word[i] = xorshift64star stream seeded by SEED
  - Each word truncated to 32 bits, serialized little-endian
  - Hash: FNV-1a/64 over those bytes
  - Pure integer math end to end. No floats anywhere — float transport can
    legally alter bits (denormal flushing); integers cannot. The GPU image for
    the integrity test is R32G32B32A32_UINT for the same reason.

Usage: expected_hash.py SEED WIDTH HEIGHT   -> prints 16 lowercase hex chars
"""
import sys

MASK64 = (1 << 64) - 1


def xorshift64star(state: int) -> tuple[int, int]:
    state &= MASK64
    state ^= (state >> 12)
    state ^= (state << 25) & MASK64
    state ^= (state >> 27)
    state &= MASK64
    return state, (state * 0x2545F4914F6CDD1D) & MASK64


def main() -> int:
    seed, w, h = int(sys.argv[1]), int(sys.argv[2]), int(sys.argv[3])
    state = seed if seed != 0 else 0x9E3779B97F4A7C15  # xorshift state must be nonzero
    h64 = 0xCBF29CE484222325  # FNV-1a/64 offset basis
    prime = 0x100000001B3
    for _ in range(w * h * 4):
        state, out = xorshift64star(state)
        word = out & 0xFFFFFFFF
        for b in word.to_bytes(4, "little"):
            h64 = ((h64 ^ b) * prime) & MASK64
    print(f"{h64:016x}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
