// bloom.h - plain Bloom filter and counting Bloom filter.
// Positions use double hashing: h1 = FNV-1a(token), h2 = djb2(token) | 1,
// position(i) = (h1 + i * h2) mod m computed in 64-bit arithmetic.
#pragma once
#include "ds.h"

inline unsigned long long bloomPos(unsigned int h1, unsigned int h2, int i, unsigned long long m) { return ((unsigned long long)h1 + (unsigned long long)i * (unsigned long long)h2) % m; }

class Bloom {
    unsigned char* bits;
    unsigned long long m;  // number of bits
    int k;  // number of hash functions

public:
    Bloom(unsigned long long mBits, int kk) : bits(nullptr), m(mBits < 1 ? 1 : mBits), k(kk) {
        bits = new unsigned char[bytes()]();
    }
    Bloom(const Bloom& o) : bits(nullptr), m(o.m), k(o.k) {
        bits = new unsigned char[bytes()];
        for (unsigned long long i = 0; i < bytes(); i++) bits[i] = o.bits[i];
    }
    Bloom& operator=(const Bloom&) = delete;
    ~Bloom() { delete[] bits; }
    unsigned long long bytes() const { return (m + 7) / 8; }
    unsigned long long size() const { return m; }
    int hashes() const { return k; }
    void add(const std::string& s) {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            unsigned long long p = bloomPos(h1, h2, i, m);
            bits[p >> 3] |= (unsigned char)(1u << (p & 7));
        }
    }
    // false = definitely absent, true = probably present. O(k).
    bool has(const std::string& s) const {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            unsigned long long p = bloomPos(h1, h2, i, m);
            if (!(bits[p >> 3] & (1u << (p & 7)))) return false;
        }
        return true;
    }
    // Bitwise OR with a filter of the same size (used by merge commits).
    void orWith(const Bloom& o) {
        if (o.m != m) return;
        for (unsigned long long i = 0; i < bytes(); i++) bits[i] |= o.bits[i];
    }
};

// Counting Bloom filter: m counters, each 0..15 (4-bit semantics in a byte).
class CountingBloom {
    unsigned char* c;
    unsigned long long m;
    int k;

public:
    CountingBloom(unsigned long long mm, int kk) : c(nullptr), m(mm < 1 ? 1 : mm), k(kk) { c = new unsigned char[m](); }
    CountingBloom(const CountingBloom&) = delete;
    CountingBloom& operator=(const CountingBloom&) = delete;
    ~CountingBloom() { delete[] c; }
    unsigned long long size() const { return m; }
    int hashes() const { return k; }
    unsigned char counter(unsigned long long i) const { return c[i]; }
    // Increments the k counters, each saturating at 15.
    void add(const std::string& s) {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            unsigned long long p = bloomPos(h1, h2, i, m);
            if (c[p] < 15) c[p]++;
        }
    }
    // Decrements the k counters; a counter at 15 is never decremented, so a
    // saturated counter may leave stale positives but never false negatives.
    void remove(const std::string& s) {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++) {
            unsigned long long p = bloomPos(h1, h2, i, m);
            if (c[p] > 0 && c[p] < 15) c[p]--;
        }
    }
    bool mayContain(const std::string& s) const {
        unsigned int h1 = fnv1a(s), h2 = djb2(s) | 1u;
        for (int i = 0; i < k; i++)
            if (c[bloomPos(h1, h2, i, m)] == 0) return false;
        return true;
    }
    unsigned long long saturated() const {
        unsigned long long n = 0;
        for (unsigned long long i = 0; i < m; i++)
            if (c[i] >= 15) n++;
        return n;
    }
};
