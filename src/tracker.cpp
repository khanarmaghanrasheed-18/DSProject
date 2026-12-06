// tracker.cpp - allocation tracker (Section 5.12).
// Every allocation in the program, including the ones std::string makes
// internally, goes through these global operator new / operator delete
// overrides, so the program can report leaks when it exits.
#include "tracker.h"
#include <cstdlib>  // malloc / free (permitted for the tracker)
#include <iostream>
#include <new>      // required by the operator new / delete signatures

static unsigned long long g_made = 0;   // allocations made since trackerBegin()
static unsigned long long g_freed = 0;  // of those, how many were freed
static bool g_begun = false;

// The set of pointers this tracker handed out (open addressing, linear
// probing, built with malloc so it never calls operator new itself).
// operator delete counts a free only if the pointer is in the set and was
// allocated after trackerBegin(). This matters when the C++ runtime is a
// separate library (for example libstdc++ as a DLL on Windows): memory it
// allocates internally with its own operator new can still be released
// through ours, and must not be counted as one of our frees.
struct Slot {
    void* p;
    bool ours;  // allocated after trackerBegin()
};
static Slot* g_slots = nullptr;
static std::size_t g_cap = 0;  // power of two
static std::size_t g_used = 0;

static std::size_t slotOf(void* p, std::size_t cap) {
    unsigned long long h = ((unsigned long long)(std::size_t)p >> 4) * 2654435761ULL;
    return (std::size_t)(h ^ (h >> 32)) & (cap - 1);
}
static void setInsert(void* p, bool ours) {
    if ((g_used + 1) * 2 > g_cap) {  // keep the table at most half full
        std::size_t ncap = g_cap ? g_cap * 2 : 1024;
        Slot* ns = (Slot*)std::malloc(ncap * sizeof(Slot));
        if (!ns) throw std::bad_alloc();
        for (std::size_t i = 0; i < ncap; i++) ns[i].p = nullptr;
        for (std::size_t i = 0; i < g_cap; i++)
            if (g_slots[i].p) {
                std::size_t j = slotOf(g_slots[i].p, ncap);
                while (ns[j].p) j = (j + 1) & (ncap - 1);
                ns[j] = g_slots[i];
            }
        std::free(g_slots);
        g_slots = ns;
        g_cap = ncap;
    }
    std::size_t j = slotOf(p, g_cap);
    while (g_slots[j].p) j = (j + 1) & (g_cap - 1);
    g_slots[j].p = p;
    g_slots[j].ours = ours;
    g_used++;
}
// Removes p from the set. Returns 0 if p is not ours at all, 1 if it was
// allocated before trackerBegin(), 2 if it was allocated after.
static int setErase(void* p) {
    if (!g_cap) return 0;
    std::size_t j = slotOf(p, g_cap);
    while (g_slots[j].p && g_slots[j].p != p) j = (j + 1) & (g_cap - 1);
    if (!g_slots[j].p) return 0;
    int result = g_slots[j].ours ? 2 : 1;
    // backward-shift deletion keeps every probe chain unbroken
    std::size_t hole = j;
    std::size_t k = (j + 1) & (g_cap - 1);
    while (g_slots[k].p) {
        std::size_t home = slotOf(g_slots[k].p, g_cap);
        bool movable = hole <= k ? (home <= hole || home > k) : (home <= hole && home > k);
        if (movable) {
            g_slots[hole] = g_slots[k];
            hole = k;
        }
        k = (k + 1) & (g_cap - 1);
    }
    g_slots[hole].p = nullptr;
    g_used--;
    return result;
}
static void noteAlloc(void* p) {
    setInsert(p, g_begun);
    if (g_begun) g_made++;
}
// Returns true if p was handed out by this tracker.
static bool noteFree(void* p) {
    int r = setErase(p);
    if (r == 2) g_freed++;
    return r != 0;
}

static void* trackedAlloc(std::size_t size) {
    if (size == 0) size = 1;
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    try { noteAlloc(p); } catch (...) { std::free(p); throw; }
    return p;
}
static void trackedFree(void* p) {
    if (!p) return;
    noteFree(p);
    std::free(p);  // memory from a foreign operator new is malloc'd too
}
// Over-aligned allocations: allocate extra room and keep the original pointer
// just before the aligned block.
static void* trackedAlignedAlloc(std::size_t size, std::size_t align) {
    if (align < sizeof(void*)) align = sizeof(void*);
    void* raw = std::malloc(size + align + sizeof(void*));
    if (!raw) throw std::bad_alloc();
    std::size_t addr = (std::size_t)raw + sizeof(void*);
    std::size_t aligned = (addr + align - 1) & ~(align - 1);
    ((void**)aligned)[-1] = raw;
    try { noteAlloc((void*)aligned); } catch (...) { std::free(raw); throw; }
    return (void*)aligned;
}
static void trackedAlignedFree(void* p) {
    if (!p) return;
    if (noteFree(p)) std::free(((void**)p)[-1]);
}

void* operator new(std::size_t s) { return trackedAlloc(s); }
void* operator new[](std::size_t s) { return trackedAlloc(s); }
void* operator new(std::size_t s, const std::nothrow_t&) noexcept {
    try { return trackedAlloc(s); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t s, const std::nothrow_t&) noexcept {
    try { return trackedAlloc(s); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { trackedFree(p); }
void operator delete[](void* p) noexcept { trackedFree(p); }
void operator delete(void* p, std::size_t) noexcept { trackedFree(p); }
void operator delete[](void* p, std::size_t) noexcept { trackedFree(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { trackedFree(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { trackedFree(p); }

void* operator new(std::size_t s, std::align_val_t a) { return trackedAlignedAlloc(s, (std::size_t)a); }
void* operator new[](std::size_t s, std::align_val_t a) { return trackedAlignedAlloc(s, (std::size_t)a); }
void* operator new(std::size_t s, std::align_val_t a, const std::nothrow_t&) noexcept {
    try { return trackedAlignedAlloc(s, (std::size_t)a); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t s, std::align_val_t a, const std::nothrow_t&) noexcept {
    try { return trackedAlignedAlloc(s, (std::size_t)a); } catch (...) { return nullptr; }
}
void operator delete(void* p, std::align_val_t) noexcept { trackedAlignedFree(p); }
void operator delete[](void* p, std::align_val_t) noexcept { trackedAlignedFree(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { trackedAlignedFree(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { trackedAlignedFree(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { trackedAlignedFree(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { trackedAlignedFree(p); }

// Allocations made by the runtime before main() started are not ours, so the
// report counts from this point on.
void trackerBegin() {
    g_made = 0;
    g_freed = 0;
    g_begun = true;
}

unsigned long long trackerLive() { return g_made - g_freed; }

int trackerReport() {
    unsigned long long made = g_made;
    unsigned long long freed = g_freed;
    unsigned long long live = made - freed;
    std::cout << "allocations: " << made << " made, " << freed << " freed, " << live << " live\n";
    if (live != 0) {
        std::cout << "LEAK: " << live << " live allocation" << (live == 1 ? "" : "s") << "\n";
        std::cout.flush();
        return 1;
    }
    std::cout.flush();
    return 0;
}
