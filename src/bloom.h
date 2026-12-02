// bloom.h - plain Bloom filter and counting Bloom filter.
// Positions use double hashing: h1 = FNV-1a(token), h2 = djb2(token) | 1,
// position(i) = (h1 + i * h2) mod m computed in 64-bit arithmetic.
#pragma once
#include "ds.h"

inline u64 bloomPos(u32 h1, u32 h2, int i, u64 m) { return ((u64)h1 + (u64)i * (u64)h2) % m; }

class Bloom {
    u8* bits;
    u64 m;  // number of bits
    int k;  // number of hash functions

public:
    Bloom(u64 mBits, int kk) : bits(nullptr), m(mBits < 1 ? 1 : mBits), k(kk) {
        bits = new u8[bytes()]();
    }
    Bloom(const Bloom& o) : bits(nullptr), m(o.m), k(o.k) {
        bits = new u8[bytes()];
        for (u64 i = 0; i < bytes(); i++) bits[i] = o.bits[i];
    }
    Bloom& operator=(const Bloom&) = delete;
    ~Bloom() { delete[] bits; }
    u64 bytes() const { return (m + 7) / 8; }
    u64 size() const { return m; }
    int hashes() const { return k; }
    void add(const std::string& s) {
        u32 h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            u64 p = bloomPos(h1, h2, i, m);
            bits[p >> 3] |= (u8)(1u << (p & 7));
        }
    }
    // false = definitely absent, true = probably present. O(k).
    bool has(const std::string& s) const {
        u32 h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            u64 p = bloomPos(h1, h2, i, m);
            if (!(bits[p >> 3] & (1u << (p & 7)))) return false;
        }
        return true;
    }
    // Bitwise OR with a filter of the same size (used by merge commits).
    void orWith(const Bloom& o) {
        if (o.m != m) return;
        for (u64 i = 0; i < bytes(); i++) bits[i] |= o.bits[i];
    }
};

// Counting Bloom filter: m counters, each 0..15 (4-bit semantics in a byte).
class CountingBloom {
    u8* c;
    u64 m;
    int k;

public:
    CountingBloom(u64 mm, int kk) : c(nullptr), m(mm < 1 ? 1 : mm), k(kk) { c = new u8[m](); }
    CountingBloom(const CountingBloom&) = delete;
    CountingBloom& operator=(const CountingBloom&) = delete;
    ~CountingBloom() { delete[] c; }
    u64 size() const { return m; }
    int hashes() const { return k; }
    u8 counter(u64 i) const { return c[i]; }
    // Increments the k counters, each saturating at 15.
    void add(const std::string& s) {
        u32 h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            u64 p = bloomPos(h1, h2, i, m);
            if (c[p] < 15) c[p]++;
        }
    }
    // Decrements the k counters; a counter at 15 is never decremented, so a
    // saturated counter may leave stale positives but never false negatives.
    void remove(const std::string& s) {
        u32 h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            u64 p = bloomPos(h1, h2, i, m);
            if (c[p] > 0 && c[p] < 15) c[p]--;
        }
    }
    bool mayContain(const std::string& s) const {
        u32 h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++)
            if (c[bloomPos(h1, h2, i, m)] == 0) return false;
        return true;
    }
    u64 saturated() const {
        u64 n = 0;
        for (u64 i = 0; i < m; i++)
            if (c[i] >= 15) n++;
        return n;
    }
};
