#pragma once
// #153: replaces the global operator new/delete of one test or benchmark executable so it can count the bytes Core
// keeps and the allocations an operation makes. Include it in exactly one translation unit of an executable that
// links liberafx_runtime statically. Every Core allocation goes through operator new (plain or aligned).
// Set gTraceBytesAtLeast to print every allocation of at least that many bytes to stderr; a Windows build with
// LIBERAFX_TRACE_STACKS defined (RelWithDebInfo, so symbols resolve) prints its call stack too.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#if defined(LIBERAFX_TRACE_STACKS) && defined(_WIN32)
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace liberafx::counting_allocator
{
inline std::atomic<std::int64_t> gLiveBytes{0};
inline std::atomic<std::uint64_t> gAllocations{0};
inline std::size_t gTraceBytesAtLeast = 0; // 0 = no trace; owner-thread setting, read without locking

// Header in front of every block: the raw pointer and the requested size.
struct Header final
{
    void *raw;
    std::size_t size;
};
inline constexpr std::size_t kLbHeaderSpace = 16;
static_assert(sizeof(Header) <= kLbHeaderSpace);

inline void trace(std::size_t size) noexcept
{
    const auto threshold = gTraceBytesAtLeast;
    gTraceBytesAtLeast = 0; // the trace itself may allocate
    std::fprintf(stderr, "alloc %zu\n", size);
#if defined(LIBERAFX_TRACE_STACKS) && defined(_WIN32)
    static const auto symbols = [] {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        return SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    }();
    (void)symbols;
    void *frames[24];
    const auto count = CaptureStackBackTrace(2, 24, frames, nullptr);
    alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 256];
    auto *symbol = reinterpret_cast<SYMBOL_INFO *>(storage);
    for (USHORT index = 0; index < count; ++index)
    {
        symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
        symbol->MaxNameLen = 255;
        if (SymFromAddr(GetCurrentProcess(), reinterpret_cast<DWORD64>(frames[index]), nullptr, symbol))
            std::fprintf(stderr, "   %s\n", symbol->Name);
    }
#endif
    gTraceBytesAtLeast = threshold;
}
inline void *allocate(std::size_t size, std::size_t alignment) noexcept
{
    if (alignment < kLbHeaderSpace) alignment = kLbHeaderSpace;
    auto *raw = static_cast<unsigned char *>(std::malloc(size + alignment + kLbHeaderSpace));
    if (!raw) return nullptr;
    auto address = reinterpret_cast<std::uintptr_t>(raw) + kLbHeaderSpace;
    address = (address + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
    auto *header = reinterpret_cast<Header *>(address - kLbHeaderSpace);
    header->raw = raw;
    header->size = size;
    gLiveBytes.fetch_add(static_cast<std::int64_t>(size), std::memory_order_relaxed);
    gAllocations.fetch_add(1, std::memory_order_relaxed);
    if (gTraceBytesAtLeast && size >= gTraceBytesAtLeast) trace(size);
    return reinterpret_cast<void *>(address);
}
inline void release(void *pointer) noexcept
{
    if (!pointer) return;
    auto *header = reinterpret_cast<Header *>(static_cast<unsigned char *>(pointer) - kLbHeaderSpace);
    gLiveBytes.fetch_sub(static_cast<std::int64_t>(header->size), std::memory_order_relaxed);
    std::free(header->raw);
}
inline void *allocateOrThrow(std::size_t size, std::size_t alignment)
{
    if (auto *pointer = allocate(size ? size : 1, alignment)) return pointer;
    throw std::bad_alloc{};
}
inline std::int64_t liveBytes() noexcept { return gLiveBytes.load(std::memory_order_relaxed); }
inline std::uint64_t allocations() noexcept { return gAllocations.load(std::memory_order_relaxed); }
} // namespace liberafx::counting_allocator

void *operator new(std::size_t size) { return liberafx::counting_allocator::allocateOrThrow(size, 16); }
void *operator new[](std::size_t size) { return liberafx::counting_allocator::allocateOrThrow(size, 16); }
void *operator new(std::size_t size, std::align_val_t alignment)
{
    return liberafx::counting_allocator::allocateOrThrow(size, static_cast<std::size_t>(alignment));
}
void *operator new[](std::size_t size, std::align_val_t alignment)
{
    return liberafx::counting_allocator::allocateOrThrow(size, static_cast<std::size_t>(alignment));
}
void *operator new(std::size_t size, const std::nothrow_t &) noexcept
{
    return liberafx::counting_allocator::allocate(size ? size : 1, 16);
}
void *operator new[](std::size_t size, const std::nothrow_t &) noexcept
{
    return liberafx::counting_allocator::allocate(size ? size : 1, 16);
}
void *operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept
{
    return liberafx::counting_allocator::allocate(size ? size : 1, static_cast<std::size_t>(alignment));
}
void *operator new[](std::size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept
{
    return liberafx::counting_allocator::allocate(size ? size : 1, static_cast<std::size_t>(alignment));
}
void operator delete(void *pointer) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete[](void *pointer) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete(void *pointer, std::size_t) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete[](void *pointer, std::size_t) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete(void *pointer, std::align_val_t) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete[](void *pointer, std::align_val_t) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete(void *pointer, std::size_t, std::align_val_t) noexcept
{
    liberafx::counting_allocator::release(pointer);
}
void operator delete[](void *pointer, std::size_t, std::align_val_t) noexcept
{
    liberafx::counting_allocator::release(pointer);
}
void operator delete(void *pointer, const std::nothrow_t &) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete[](void *pointer, const std::nothrow_t &) noexcept { liberafx::counting_allocator::release(pointer); }
void operator delete(void *pointer, std::align_val_t, const std::nothrow_t &) noexcept
{
    liberafx::counting_allocator::release(pointer);
}
void operator delete[](void *pointer, std::align_val_t, const std::nothrow_t &) noexcept
{
    liberafx::counting_allocator::release(pointer);
}
