#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <new>
#include <sstream>
#include <stdexcept>
#include <string>

namespace md::test {

inline thread_local bool gForbidAllocations = false;
inline thread_local std::size_t gForbiddenAllocationCount = 0;

struct AllocationGuard {
    AllocationGuard() noexcept {
        gForbiddenAllocationCount = 0;
        gForbidAllocations = true;
    }
    ~AllocationGuard() noexcept {
        gForbidAllocations = false;
    }
    AllocationGuard(const AllocationGuard&) = delete;
    AllocationGuard& operator=(const AllocationGuard&) = delete;

    [[nodiscard]] std::size_t count() const noexcept {
        return gForbiddenAllocationCount;
    }
};

inline int gFailures = 0;

inline void recordFailure(const char* file, int line, const std::string& msg) {
    // Suspend allocation tracking while formatting failure diagnostics so test
    // reporting never produces false-positive allocation counts.
    const bool prevForbid = gForbidAllocations;
    gForbidAllocations = false;
    ++gFailures;
    std::cerr << "[FAIL] " << file << ":" << line << " - " << msg << "\n";
    gForbidAllocations = prevForbid;
}

} // namespace md::test

#define MD_EXPECT_TRUE(cond)                                                              \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            ::md::test::recordFailure(__FILE__, __LINE__, "Expected true: " #cond);       \
        }                                                                                 \
    } while (false)

#define MD_EXPECT_EQ(a, b)                                                                \
    do {                                                                                  \
        const auto& _va = (a);                                                            \
        const auto& _vb = (b);                                                            \
        if (!(_va == _vb)) {                                                              \
            const bool _prev = ::md::test::gForbidAllocations;                            \
            ::md::test::gForbidAllocations = false;                                       \
            std::ostringstream _oss;                                                      \
            _oss << "Expected equality (" #a " == " #b ")";                               \
            ::md::test::recordFailure(__FILE__, __LINE__, _oss.str());                    \
            ::md::test::gForbidAllocations = _prev;                                       \
        }                                                                                 \
    } while (false)

#define MD_EXPECT_NEAR(a, b, tol)                                                         \
    do {                                                                                  \
        const double _va = static_cast<double>(a);                                        \
        const double _vb = static_cast<double>(b);                                        \
        const double _vt = static_cast<double>(tol);                                      \
        if (std::abs(_va - _vb) > _vt) {                                                  \
            const bool _prev = ::md::test::gForbidAllocations;                            \
            ::md::test::gForbidAllocations = false;                                       \
            std::ostringstream _oss;                                                      \
            _oss << "Expected " << #a << " (" << _va << ") within " << _vt << " of "      \
                 << #b << " (" << _vb << ")";                                             \
            ::md::test::recordFailure(__FILE__, __LINE__, _oss.str());                    \
            ::md::test::gForbidAllocations = _prev;                                       \
        }                                                                                 \
    } while (false)

/**
 * Global C++ allocation hooks for unit tests (compiled when MD_ENABLE_ALLOC_HOOK is defined).
 *
 * Intercepted mechanisms:
 *   - Global throwing and nothrow operator new / operator new[]
 *   - C++17 aligned throwing and nothrow operator new(size_t, std::align_val_t) / new[]
 *
 * Known limitation:
 *   - Direct C library calls to malloc() / calloc() / realloc() / posix_memalign() that
 *     bypass C++ operator new are NOT intercepted by these global overrides.
 */
#ifdef MD_ENABLE_ALLOC_HOOK
namespace md::test::detail {

inline void* allocUnaligned(std::size_t sz) noexcept {
    if (gForbidAllocations) {
        ++gForbiddenAllocationCount;
    }
    return std::malloc(sz == 0 ? 1 : sz);
}

inline void* allocAligned(std::size_t sz, std::align_val_t al) noexcept {
    if (gForbidAllocations) {
        ++gForbiddenAllocationCount;
    }
    const std::size_t align = std::max(static_cast<std::size_t>(al), sizeof(void*));
    const std::size_t bytes = sz == 0 ? 1 : sz;
    void* ptr = nullptr;
    if (::posix_memalign(&ptr, align, bytes) != 0) {
        return nullptr;
    }
    return ptr;
}

#if defined(__GNUC__) && !defined(__clang__)
__attribute__((noinline))
#endif
inline void freeRaw(void* p) noexcept {
    std::free(p);
}

} // namespace md::test::detail

void* operator new(std::size_t sz) {
    if (void* p = md::test::detail::allocUnaligned(sz)) {
        return p;
    }
    throw std::bad_alloc();
}

void* operator new(std::size_t sz, const std::nothrow_t&) noexcept {
    return md::test::detail::allocUnaligned(sz);
}

void* operator new[](std::size_t sz) {
    return ::operator new(sz);
}

void* operator new[](std::size_t sz, const std::nothrow_t&) noexcept {
    return md::test::detail::allocUnaligned(sz);
}

void operator delete(void* p) noexcept { md::test::detail::freeRaw(p); }
void operator delete(void* p, std::size_t) noexcept { md::test::detail::freeRaw(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { md::test::detail::freeRaw(p); }
void operator delete[](void* p) noexcept { md::test::detail::freeRaw(p); }
void operator delete[](void* p, std::size_t) noexcept { md::test::detail::freeRaw(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { md::test::detail::freeRaw(p); }

#if defined(__cpp_aligned_new)
void* operator new(std::size_t sz, std::align_val_t al) {
    if (void* p = md::test::detail::allocAligned(sz, al)) {
        return p;
    }
    throw std::bad_alloc();
}

void* operator new(std::size_t sz, std::align_val_t al, const std::nothrow_t&) noexcept {
    return md::test::detail::allocAligned(sz, al);
}

void* operator new[](std::size_t sz, std::align_val_t al) {
    return ::operator new(sz, al);
}

void* operator new[](std::size_t sz, std::align_val_t al, const std::nothrow_t&) noexcept {
    return md::test::detail::allocAligned(sz, al);
}

void operator delete(void* p, std::align_val_t) noexcept { md::test::detail::freeRaw(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { md::test::detail::freeRaw(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { md::test::detail::freeRaw(p); }
void operator delete[](void* p, std::align_val_t) noexcept { md::test::detail::freeRaw(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { md::test::detail::freeRaw(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { md::test::detail::freeRaw(p); }
#endif
#endif
