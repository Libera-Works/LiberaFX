// The binary blocks of a package (#589, liberafx/engine/Package/LbPackageBlock.h): the bytes are fixed, and what is cut, swapped, moved or
// changed is refused with the place, without a crash, a read past the end or a large allocation.
#include "../../Source/Package/LbPackageLibraries.h"
#include "../Gpu/GpuPayloadFixture.h"
#include "../TestCheck.h"
#include "PackageBlockEncoder.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <exception>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace liberafx_package_block_tests {
using namespace liberafx::blocks;
using liberafx::blocks::test::Bytes;

auto word(const Bytes& bytes, std::size_t at) -> std::uint32_t
{
    auto value = std::uint32_t{};
    std::memcpy(&value, bytes.data() + at, sizeof value);
    return value;
}

void put(Bytes& bytes, std::size_t at, std::uint32_t value) { std::memcpy(bytes.data() + at, &value, sizeof value); }

struct Opened final { BlockFault fault; std::string message; };

// From memory of exactly this size, so that a checked build sees a read past the end.
auto open(const Bytes& bytes) -> Opened
{
    const auto copy = std::unique_ptr<std::uint8_t[]>(new std::uint8_t[bytes.size() + 1]);
    auto out = Opened{};
    for (const auto shift : {std::size_t{0}, std::size_t{1}}) // at a multiple of 8, and not
    {
        std::copy(bytes.begin(), bytes.end(), copy.get() + shift);
        auto block = Block{};
        auto message = std::string{};
        const auto fault = block.open(kLbGpuBlock, copy.get() + shift, bytes.size(), message);
        LIBERAFX_CHECK((fault == BlockFault::None) == message.empty() && (block.info() != nullptr) == message.empty());
        if (shift != 0) LIBERAFX_CHECK(fault == out.fault && message == out.message);
        out = {fault, message};
    }
    return out;
}

void refused(const Bytes& bytes, const char* expected, BlockFault fault = BlockFault::Damaged)
{
    const auto result = open(bytes);
    if (result.message.find(expected) == std::string::npos) std::fprintf(stderr, "expected '%s', got '%s'\n", expected, result.message.c_str());
    LIBERAFX_CHECK(result.fault == fault && result.message.find(expected) != std::string::npos);
}

// The smallest block, byte by byte: Converter/Gpu/PackageBlock.cs writes the same (PackageBlockTests.cs).
void fixedBytes()
{
    const auto bytes = test::encode(kLbGpuBlock, R"({"version":1,"containers":["00112233-4455-6677-8899-aabbccddeeff"],"programs":[]})");
    const auto scope = sizeof(GpuScopeRecord);
    LIBERAFX_CHECK(bytes.size() == 64 + (scope + 15) / 16 * 16 + 16 + 1);
    LIBERAFX_CHECK(std::string(bytes.begin(), bytes.begin() + 4) == "LFGE" && word(bytes, 4) == kLbGpuBlock.version && word(bytes, 8) == bytes.size());
    LIBERAFX_CHECK(word(bytes, 12) == 2 && word(bytes, 16) == bytes.size() - 1 && word(bytes, 20) == 1 && word(bytes, 24) == 0 && word(bytes, 28) == 0);
    LIBERAFX_CHECK(word(bytes, 32) == 0 && word(bytes, 36) == scope && word(bytes, 40) == 1 && word(bytes, 44) == 64);
    LIBERAFX_CHECK(word(bytes, 48) == 1 && word(bytes, 52) == 16 && word(bytes, 56) == 1 && word(bytes, 60) == bytes.size() - 17);
    for (auto index = 0u; index < 16u; ++index) LIBERAFX_CHECK(bytes[bytes.size() - 17 + index] == index * 0x11); // as it is written
    LIBERAFX_CHECK(word(bytes, 64) == 0 && word(bytes, 68) == 1 && open(bytes).fault == BlockFault::None);
}

auto full() -> Bytes
{
    const auto scope = liberafx_gpu_payload_fixture::scope();
    return test::gpuBlock(scope.containers, scope.programs);
}

void wholeBlock()
{
    const auto bytes = full();
    LIBERAFX_CHECK(open(bytes).fault == BlockFault::None);
    refused({}, "there is no LFGE block");
    refused({'L', 'F', 'G', 'X', 0, 0, 0, 0}, "there is no LFGE block");
    for (const auto* old : {"[]", " {\"version\":1}", "[{\"id\":1}]"})
        refused(Bytes(old, old + std::strlen(old)), "made by an older tool: export the effect again", BlockFault::Unsupported);
    // Cut at each length, and longer than it says.
    for (auto size = std::size_t{}; size < bytes.size(); ++size) LIBERAFX_CHECK(open(Bytes(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size))).fault == BlockFault::Damaged);
    for (auto size = sizeof(BlockHeader); size < bytes.size(); ++size) // and with a header that agrees
    {
        auto cut = Bytes(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size));
        put(cut, 8, static_cast<std::uint32_t>(size));
        LIBERAFX_CHECK(open(cut).fault == BlockFault::Damaged);
    }
    auto longer = bytes;
    longer.push_back(0);
    refused(longer, "bytes, not");
    put(longer, 8, static_cast<std::uint32_t>(longer.size()));
    refused(longer, "behind its data");

    auto version = bytes;
    put(version, 4, kLbGpuBlock.version + 1);
    refused(version, "export the effect again", BlockFault::Unsupported);
    auto block = Block{};
    auto message = std::string{};
    LIBERAFX_CHECK(block.open(kLbGpuBlock, bytes.data(), bytes.size(), message) == BlockFault::None);
    const auto other = swapped(block);
    refused(other, "made for the other byte order", BlockFault::Unsupported);
    LIBERAFX_CHECK(other.size() == bytes.size() && other[0] == 'E' && other[8] == bytes[11]);
    LIBERAFX_CHECK(withData(block, [](std::uint32_t, std::uint32_t, const FieldInfo&, Span<std::uint8_t> present) { return present; }) == bytes);
    // The same texts are one name, and a reader finds them.
    const auto programs = block.table<GpuProgramRecord>();
    LIBERAFX_CHECK(programs.size() == 1 && programs[0].nodeId[0] == 0x11 && block.table<GpuContainerRecord>().size() == 2);
}

// Every word of the header, the directory and the records, with values that a count, an offset or a choice must not have: a checked build
// must see nothing, and what is still accepted must be readable from end to end.
void wrongWords()
{
    const auto bytes = full();
    const auto names = std::size_t{word(bytes, 16)};
    const auto render = liberafx_gpu_payload_fixture::scope().render;
    auto accepted = std::size_t{};
    for (auto at = std::size_t{}; at < names; at += 4)
        for (const auto value : {0u, 1u, 0x7fffffffu, 0x80000000u, 0xfffffff0u, 0xffffffffu, word(bytes, at) + 1, word(bytes, at) - 1, word(bytes, at) + 16})
        {
            auto changed = bytes;
            put(changed, at, value);
            if (open(changed).fault != BlockFault::None)
            {
                LIBERAFX_CHECK(at < 8 || open(changed).fault == BlockFault::Damaged);
                continue;
            }
            LIBERAFX_CHECK(at >= sizeof(BlockHeader) + word(bytes, 12) * sizeof(TableEntry) || value == word(bytes, at));
            ++accepted;
            auto out = liberafx::gpu_payload::ScopePayload{};
            (void)liberafx::gpu_payload::readGpuPayload({changed.data(), changed.size(), reinterpret_cast<const std::uint8_t*>(render.data()), render.size()}, out);
        }
    LIBERAFX_CHECK(accepted > 0);
}

// One wrong thing at a time, and the message names it.
void places()
{
    const auto bytes = full();
    auto block = Block{};
    auto message = std::string{};
    LIBERAFX_CHECK(block.open(kLbGpuBlock, bytes.data(), bytes.size(), message) == BlockFault::None);
    const auto at = [&](const auto& record, std::size_t field) { return static_cast<std::size_t>(reinterpret_cast<const std::uint8_t*>(&record) - block.bytes()) + field; };
    const auto wrong = [&](std::size_t place, std::uint32_t value, const char* expected) {
        auto changed = bytes;
        put(changed, place, value);
        refused(changed, expected);
    };
    const auto& metadata = block.table<GpuMetadataRecord>()[0];
    const auto& kernel = block.table<GpuKernelRecord>()[0];
    const auto& scope = block.table<GpuScopeRecord>()[0];
    wrong(at(metadata, offsetof(GpuMetadataRecord, contentHash)), word(bytes, 20) + 5, "(GpuMetadata), record 0, field contentHash names a place that is no start of a name");
    wrong(at(metadata, offsetof(GpuMetadataRecord, contentHash)), 2, "field contentHash names a place that is no start of a name");
    wrong(at(metadata, offsetof(GpuMetadataRecord, dynamicSpawnRate)), 2, "field dynamicSpawnRate is neither yes nor no");
    wrong(at(kernel, offsetof(GpuKernelRecord, stage)), 2, "(GpuKernel), record 0, field stage is no known choice");
    wrong(at(kernel, offsetof(GpuKernelRecord, packet)), 0, "data at a wrong place");
    wrong(at(kernel, offsetof(GpuKernelRecord, packet) + 4), 0xffffffffu, "data at a wrong place");
    wrong(at(scope, offsetof(GpuScopeRecord, programs)), 1, "(GpuScope), record 0, field programs names rows at a wrong place");
    wrong(at(scope, offsetof(GpuScopeRecord, programs) + 4), 0xffffffffu, "field programs names rows at a wrong place");
    wrong(at(scope, offsetof(GpuScopeRecord, programs) + 4), 0, "has rows that nothing names");
    wrong(40, 2, "is at a wrong place or has a wrong size");
    // An id of zeros, a number that is none, names that are no text.
    auto changed = bytes;
    std::fill_n(changed.begin() + static_cast<std::ptrdiff_t>(at(block.table<GpuContainerRecord>()[1], 0)), 16, std::uint8_t{});
    refused(changed, "(GpuContainer), record 1, field id has no id");
    changed = bytes;
    const auto infinite = std::numeric_limits<double>::infinity();
    std::memcpy(changed.data() + at(block.table<GpuFieldSourceRecord>()[0], offsetof(GpuFieldSourceRecord, cell)), &infinite, sizeof infinite);
    refused(changed, "field cell is not a finite number");
    changed = bytes;
    changed[word(bytes, 16) + 1] = 0xff;
    refused(changed, "its names are wrong");
}

// #227: the values of a sprite's timeline may stand in the package's library; the loader puts them into the block.
void library()
{
    using namespace liberafx::package_libraries;
    const auto numbers = std::array<double, 3>{1, 2.5, -3};
    auto entry = Entry{liberafx::kLbPackageLibrarySpriteValues, {}, Bytes(sizeof numbers)};
    std::memcpy(entry.payload.data(), numbers.data(), sizeof numbers);
    entry.key = key(entry.kind, entry.payload.data(), entry.payload.size());
    auto id = std::string{};
    for (auto index = 0u; index < 16u; ++index)
    {
        char digits[4];
        std::snprintf(digits, sizeof digits, "%02x", entry.key[index]);
        id += (index == 4 || index == 6 || index == 8 || index == 10 ? "-" : "") + std::string(digits);
    }
    const auto with = [](const std::string& animation) {
        const auto scope = liberafx_gpu_payload_fixture::scope();
        return test::gpuBlock(scope.containers, liberafx_gpu_payload_fixture::replace(scope.programs, R"("frameBlend":true,)",
            R"("frameBlend":true,"spriteAnimation":{"partCount":1,)" + animation + "},"));
    };
    const auto named = with(R"("library":")" + id + R"(","values":[])");
    const auto whole = with(R"("values":[1,2.5,-3])");
    LIBERAFX_CHECK(open(named).fault == BlockFault::None && open(whole).fault == BlockFault::None && named != whole);
    auto package = liberafx::SpawnablePackage{};
    package.templates.resize(1);
    package.rootGpuBlock = package.templates[0].gpuBlock = named;
    LIBERAFX_CHECK(expand({entry}, package) && package.rootGpuBlock == whole && package.templates[0].gpuBlock == whole);
    LIBERAFX_CHECK(!expand({entry}, package)); // nothing names it any more
    package.rootGpuBlock = named;
    LIBERAFX_CHECK(!expand({}, package)); // no such entry
    auto text = entry;
    text.kind = liberafx::kLbPackageLibrarySpriteAnimation;
    LIBERAFX_CHECK(!expand({text}, package)); // an entry of another kind
    entry.payload.pop_back();
    package.rootGpuBlock = named;
    LIBERAFX_CHECK(!expand({entry}, package)); // no whole numbers
}
}

int main()
{
    using namespace liberafx_package_block_tests;
    try
    {
        fixedBytes();
        wholeBlock();
        wrongWords();
        places();
        library();
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
