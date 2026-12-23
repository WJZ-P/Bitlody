#pragma once
// Finds memory allocations in code that must be safe on the audio thread:
//
//     { const NoAllocScope guard; device.process(...); CHECK(guard.count() == 0); }
//
// Include this header in exactly one .cpp of a test program with BITLODY_NOALLOC_IMPLEMENTATION defined.
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace bitlody::testing {

inline thread_local bool allocationsForbidden = false;
inline thread_local int allocationCount = 0;

class NoAllocScope {
public:
    NoAllocScope() { allocationCount = 0; allocationsForbidden = true; }
    ~NoAllocScope() { allocationsForbidden = false; }
    int count() const noexcept { return allocationCount; }
};

}  // namespace bitlody::testing

#ifdef BITLODY_NOALLOC_IMPLEMENTATION
#ifdef _WIN32
#include <malloc.h>
#endif

namespace {
void* countedAlloc(std::size_t size, std::size_t alignment) {
    if (bitlody::testing::allocationsForbidden) ++bitlody::testing::allocationCount;
    if (size == 0) size = 1;
#ifdef _WIN32
    void* p = _aligned_malloc(size, alignment);
#else
    void* p = nullptr;
    if (alignment <= alignof(std::max_align_t)) p = std::malloc(size);
    else if (posix_memalign(&p, alignment, size) != 0) p = nullptr;
#endif
    if (!p) throw std::bad_alloc();
    return p;
}
void countedFree(void* p) noexcept {
    if (p && bitlody::testing::allocationsForbidden) ++bitlody::testing::allocationCount;
#ifdef _WIN32
    _aligned_free(p);
#else
    std::free(p);
#endif
}
}  // namespace

void* operator new(std::size_t n) { return countedAlloc(n, alignof(std::max_align_t)); }
void* operator new[](std::size_t n) { return countedAlloc(n, alignof(std::max_align_t)); }
void* operator new(std::size_t n, std::align_val_t a) { return countedAlloc(n, static_cast<std::size_t>(a)); }
void* operator new[](std::size_t n, std::align_val_t a) { return countedAlloc(n, static_cast<std::size_t>(a)); }
void operator delete(void* p) noexcept { countedFree(p); }
void operator delete[](void* p) noexcept { countedFree(p); }
void operator delete(void* p, std::size_t) noexcept { countedFree(p); }
void operator delete[](void* p, std::size_t) noexcept { countedFree(p); }
void operator delete(void* p, std::align_val_t) noexcept { countedFree(p); }
void operator delete[](void* p, std::align_val_t) noexcept { countedFree(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { countedFree(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { countedFree(p); }
#endif
