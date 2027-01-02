#pragma once
// #153: replaces the global operator new/delete of one test or benchmark executable so it can count the bytes Core
// keeps and the allocations an operation makes. Include it in exactly one translation unit of an executable that
// links liberafx_runtime statically. Every Core allocation goes through operator new (plain or aligned).
// Set gTraceBytesAtLeast to print every allocation of at least that many bytes to stderr; a Windows build with
// LIBERAFX_TRACE_STACKS defined (RelWithDebInfo, so symbols resolve) prints its call stack too.
// The same build can also report what is still held (#153 survey): set gLiveSitesAtLeast, run the operation, then call
// printLiveSites(), which groups the blocks still alive by their call stack (fixed table, no allocation while tracking).
#include "LibraryAllocations.h"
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
#include <algorithm>
#include <iterator>
#include <string>
#include <type_traits>
#include <vector>
#endif

namespace liberafx::counting_allocator
{
inline std::atomic<std::int64_t> gLiveBytes{0};
inline std::atomic<std::uint64_t> gAllocations{0};
inline thread_local int gFailIn = 0;      // n: the n-th allocation of this thread from now on throws bad_alloc, once. 0: none
static_assert(std::is_trivially_destructible_v<decltype(gFailIn)>);
inline std::size_t gTraceBytesAtLeast = 0; // 0 = no trace; owner-thread setting, read without locking
inline std::size_t gLiveSitesAtLeast = 0;  // 0 = off; blocks of at least this size are remembered until freed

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
#if defined(LIBERAFX_TRACE_STACKS) && defined(_WIN32)
// Live blocks by address (open addressing, tombstones); the stacks are resolved only when printed.
inline constexpr std::size_t kLbLiveSlots = 1u << 18, kLbLiveFrames = 12;
struct LiveBlock final
{
    void *pointer;
    std::size_t size;
    void *frames[kLbLiveFrames];
};
inline LiveBlock *liveTable()
{
    static auto *table = static_cast<LiveBlock *>(std::calloc(kLbLiveSlots, sizeof(LiveBlock)));
    return table;
}
inline void *const kLbLiveTombstone = reinterpret_cast<void *>(1);
inline std::size_t liveSlot(const void *pointer) noexcept
{
    return (reinterpret_cast<std::uintptr_t>(pointer) >> 4) * 0x9E3779B97F4A7C15ull >> (64 - 18);
}
inline void rememberLive(void *pointer, std::size_t size) noexcept
{
    auto *table = liveTable();
    for (auto probe = liveSlot(pointer), tries = std::size_t{}; tries < kLbLiveSlots; ++tries, probe = (probe + 1) % kLbLiveSlots)
    {
        if (table[probe].pointer && table[probe].pointer != kLbLiveTombstone) continue;
        table[probe].pointer = pointer;
        table[probe].size = size;
        std::fill(std::begin(table[probe].frames), std::end(table[probe].frames), nullptr);
        CaptureStackBackTrace(2, static_cast<DWORD>(kLbLiveFrames), table[probe].frames, nullptr);
        return;
    }
}
inline void forgetLive(void *pointer) noexcept
{
    auto *table = liveTable();
    for (auto probe = liveSlot(pointer), tries = std::size_t{}; tries < kLbLiveSlots; ++tries, probe = (probe + 1) % kLbLiveSlots)
    {
        if (!table[probe].pointer) return;
        if (table[probe].pointer != pointer) continue;
        table[probe].pointer = kLbLiveTombstone;
        return;
    }
}
// Prints the live blocks grouped by the first `depth` liberafx frames of their stacks, largest first.
inline void printLiveSites(std::size_t depth = 3, std::size_t lines = 20)
{
    const auto threshold = gLiveSitesAtLeast;
    gLiveSitesAtLeast = 0;
    gTraceBytesAtLeast = 0;
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    static const auto symbols = SymInitialize(GetCurrentProcess(), nullptr, TRUE);
    (void)symbols;
    struct Site final
    {
        std::string name;
        std::size_t bytes = 0, blocks = 0;
    };
    auto sites = std::vector<Site>{};
    auto *table = liveTable();
    alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 256];
    auto *symbol = reinterpret_cast<SYMBOL_INFO *>(storage);
    for (auto index = std::size_t{}; index < kLbLiveSlots; ++index)
    {
        const auto &block = table[index];
        if (!block.pointer || block.pointer == kLbLiveTombstone) continue;
        auto name = std::string{};
        auto kept = std::size_t{};
        for (auto *frame : block.frames)
        {
            if (!frame || kept == depth) break;
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = 255;
            if (!SymFromAddr(GetCurrentProcess(), reinterpret_cast<DWORD64>(frame), nullptr, symbol)) continue;
            const auto text = std::string(symbol->Name);
            if (text.rfind("liberafx::", 0) != 0 || text.find("counting_allocator") != std::string::npos) continue;
            name += (kept++ ? " < " : "") + text.substr(10);
        }
        if (name.empty()) name = "(outside liberafx)";
        auto found = std::find_if(sites.begin(), sites.end(), [&](const Site &site) { return site.name == name; });
        if (found == sites.end()) found = sites.insert(sites.end(), Site{name});
        found->bytes += block.size;
        ++found->blocks;
    }
    std::sort(sites.begin(), sites.end(), [](const Site &a, const Site &b) { return a.bytes > b.bytes; });
    for (auto index = std::size_t{}; index < sites.size() && index < lines; ++index)
        std::fprintf(stderr, "live %10zu bytes %6zu blocks  %s\n", sites[index].bytes, sites[index].blocks, sites[index].name.c_str());
    gLiveSitesAtLeast = threshold;
}
#endif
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
    if (!test_check::isOfTheLibrary(size)) gAllocations.fetch_add(1, std::memory_order_relaxed);
    if (gTraceBytesAtLeast && size >= gTraceBytesAtLeast) trace(size);
#if defined(LIBERAFX_TRACE_STACKS) && defined(_WIN32)
    if (gLiveSitesAtLeast && size >= gLiveSitesAtLeast) rememberLive(reinterpret_cast<void *>(address), size);
#endif
    return reinterpret_cast<void *>(address);
}
inline void release(void *pointer) noexcept
{
    if (!pointer) return;
    auto *header = reinterpret_cast<Header *>(static_cast<unsigned char *>(pointer) - kLbHeaderSpace);
#if defined(LIBERAFX_TRACE_STACKS) && defined(_WIN32)
    forgetLive(pointer); // also blocks remembered before tracking was switched off
#endif
    gLiveBytes.fetch_sub(static_cast<std::int64_t>(header->size), std::memory_order_relaxed);
    std::free(header->raw);
}
inline void *allocateOrThrow(std::size_t size, std::size_t alignment)
{
    if (gFailIn > 0 && --gFailIn == 0) throw std::bad_alloc{};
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
