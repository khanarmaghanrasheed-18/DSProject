// tracker.cpp - allocation tracker (Section 5.12).
// Every allocation in the program, including the ones std::string makes
// internally, goes through these global operator new / operator delete
// overrides, so the program can report leaks when it exits.
#include "tracker.h"
#include <cstdlib>  // malloc / free (permitted for the tracker)
#include <iostream>
#include <new>      // required by the operator new / delete signatures

static unsigned long long g_made = 0;
static unsigned long long g_freed = 0;
static unsigned long long g_baseMade = 0;
static unsigned long long g_baseFreed = 0;

static void* trackedAlloc(std::size_t size) {
    if (size == 0) size = 1;
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    g_made++;
    return p;
}
static void trackedFree(void* p) {
    if (!p) return;
    g_freed++;
    std::free(p);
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
    g_made++;
    return (void*)aligned;
}
static void trackedAlignedFree(void* p) {
    if (!p) return;
    g_freed++;
    std::free(((void**)p)[-1]);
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
    g_baseMade = g_made;
    g_baseFreed = g_freed;
}

unsigned long long trackerLive() { return (g_made - g_baseMade) - (g_freed - g_baseFreed); }

int trackerReport() {
    unsigned long long made = g_made - g_baseMade;
    unsigned long long freed = g_freed - g_baseFreed;
    unsigned long long live = made >= freed ? made - freed : 0;
    std::cout << "allocations: " << made << " made, " << freed << " freed, " << live << " live\n";
    if (live != 0) {
        std::cout << "LEAK: " << live << " live allocation" << (live == 1 ? "" : "s") << "\n";
        std::cout.flush();
        return 1;
    }
    std::cout.flush();
    return 0;
}
