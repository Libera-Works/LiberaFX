// #215/#227 (docs/design/shared-libraries.md §3): a package's library block. Keys are checked against the content,
// every {"$library":"<key>"} in a JSON blob is replaced by its entry, references to no entry and unused entries are
// refused. With a fixture (particle-sprite/cpu-sequence.lfxp) the loader expands it and a corrupted key or payload is
// refused.
#include "../Core/LbPackageLibraries.h"
#include "liberafx/LbDrawDescription.h"
#include "liberafx/LbSpawnablePackage.h"
#include "liberafx/gpu/LbGpuPayload.h"
#include "TestCheck.h"

#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#define require(...) LIBERAFX_CHECK(__VA_ARGS__)

namespace liberafx_package_library_tests {

using liberafx::package_libraries::Entry;

auto bytes(const std::string& text) -> std::vector<std::uint8_t> { return {text.begin(), text.end()}; }

auto entry(const std::string& payload) -> Entry
{
    auto result = Entry{liberafx::kLbPackageLibrarySpriteAnimation, {}, bytes(payload)};
    auto hashed = std::vector<std::uint8_t>{result.kind};
    hashed.insert(hashed.end(), result.payload.begin(), result.payload.end());
    const auto hex = liberafx::gpu_payload::sha256Hex(hashed.data(), hashed.size());
    for (auto index = 0u; index < 16u; ++index)
        result.key[index] = static_cast<std::uint8_t>(std::stoul(hex.substr(index * 2, 2), nullptr, 16));
    return result;
}

auto hex(const Entry& item) -> std::string
{
    static const char* digits = "0123456789abcdef";
    auto text = std::string{};
    for (auto value : item.key) { text += digits[value >> 4]; text += digits[value & 15]; }
    return text;
}

auto reference(const Entry& item) -> std::string { return "{\"$library\":\"" + hex(item) + "\"}"; }

auto read(const char* path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

auto find(const std::vector<std::uint8_t>& data, const std::string& text) -> std::size_t
{
    for (auto index = std::size_t{}; index + text.size() <= data.size(); ++index)
        if (std::equal(text.begin(), text.end(), data.begin() + static_cast<std::ptrdiff_t>(index))) return index;
    return data.size();
}

}

int main(int argc, char** argv)
{
    using namespace liberafx_package_library_tests;
    namespace libs = liberafx::package_libraries;
    const auto timeline = std::string("{\"version\":1,\"partCount\":1,\"values\":[1,2,3]}");
    const auto other = std::string("{\"version\":1,\"partCount\":1,\"values\":[4]}");
    auto entries = std::vector<Entry>{entry(timeline), entry(other)};
    require(libs::validEntries(entries));

    // Expansion of one blob, a string that only looks like a reference is left alone.
    auto json = bytes("{\"a\":" + reference(entries[0]) + ",\"b\":[" + reference(entries[1]) + "," + reference(entries[0]) +
        "],\"c\":\"{\\\"$library\\\":\\\"x\\\"}\"}");
    auto used = std::vector<bool>(entries.size(), false);
    require(libs::expandBlob(entries, json, used));
    require(std::string(json.begin(), json.end()) == "{\"a\":" + timeline + ",\"b\":[" + other + "," + timeline +
        "],\"c\":\"{\\\"$library\\\":\\\"x\\\"}\"}");
    require(used[0] && used[1]);

    // A reference to no entry, a malformed reference, a key that is not the content's, a repeated key.
    auto unknown = bytes("{\"a\":{\"$library\":\"00000000000000000000000000000000\"}}");
    require(!libs::expandBlob(entries, unknown, used));
    auto malformed = bytes("{\"a\":{\"$library\":\"00\"}}");
    require(!libs::expandBlob(entries, malformed, used));
    auto badKey = entries;
    badKey[1].key[0] ^= 1u;
    require(!libs::validEntries(badKey));
    auto repeated = std::vector<Entry>{entries[0], entries[0]};
    require(!libs::validEntries(repeated));

    // Every entry must be used somewhere in the package.
    auto package = liberafx::SpawnablePackage{};
    package.rootRenderConfiguration = bytes("{\"x\":" + reference(entries[0]) + "}");
    require(!libs::expand(entries, package));
    package.rootGpuProgramsJson = bytes("{\"y\":" + reference(entries[1]) + "}");
    package.rootRenderConfiguration = bytes("{\"x\":" + reference(entries[0]) + "}");
    require(libs::expand(entries, package));

    // #215: a soft library file registers its content by key (counted); a package naming it is missing it until then.
    const auto points = std::vector<std::uint8_t>{0, 1, 2, 3, 4, 5};
    auto file = bytes("LFXL");
    auto u32 = [&](std::uint32_t value) { for (auto i = 0; i < 4; ++i) file.push_back(static_cast<std::uint8_t>(value >> (8 * i))); };
    u32(1);
    for (auto i = 0; i < 16; ++i) file.push_back(static_cast<std::uint8_t>(0xa0 + i));
    u32(5);
    for (const auto c : std::string("Rocks")) file.push_back(static_cast<std::uint8_t>(c));
    file.insert(file.end(), {2, 0, 0, 0});
    for (auto i = 0; i < 8; ++i) file.push_back(i == 0 ? 3 : 0);
    u32(static_cast<std::uint32_t>(points.size()));
    file.insert(file.end(), points.begin(), points.end());
    auto container = libs::Container{};
    require(libs::readContainer(file.data(), file.size(), container));
    require(container.name == "Rocks" && container.kind == 2 && container.revision == 3 && container.payload == points);
    require(container.key == libs::key(2, points.data(), points.size()));
    auto truncated = file;
    truncated.pop_back();
    require(!libs::readContainer(truncated.data(), truncated.size(), container) ||
            container.key != libs::key(2, points.data(), points.size()));
    auto softPackage = liberafx::SpawnablePackage{};
    softPackage.softLibraries.push_back(libs::key(2, points.data(), points.size()));
    require(libs::missing(softPackage) == 1 && !libs::find(softPackage.softLibraries[0]));
    auto registered = std::array<std::uint8_t, 16>{};
    require(libs::registerContainer(file.data(), file.size(), registered) && registered == softPackage.softLibraries[0]);
    require(libs::registerContainer(file.data(), file.size(), registered));
    require(libs::missing(softPackage) == 0 && libs::find(registered) && *libs::find(registered) == points);
    require(libs::unregisterKey(registered) && libs::missing(softPackage) == 0); // counted: one registration left
    require(libs::unregisterKey(registered) && libs::missing(softPackage) == 1);
    require(!libs::unregisterKey(registered));
    // A hard entry held by a package serves the same key while the package lives.
    {
        const auto held = libs::hold(registered, points);
        require(libs::find(registered) == held && libs::missing(softPackage) == 0);
    }
    require(!libs::find(registered));

    if (argc < 2) return 0;
    // The fixture: the compiler wrote the timeline into the block; loading gives the render configuration back whole.
    const auto fixture = read(argv[1]);
    require(!fixture.empty());
    require(find(fixture, "{\"$library\":\"") < fixture.size());
    auto loaded = liberafx::SpawnablePackage{};
    require(liberafx::loadSpawnablePackage(fixture.data(), fixture.size(), loaded) == liberafx::Result::Ok);
    const auto render = std::string(loaded.rootRenderConfiguration.begin(), loaded.rootRenderConfiguration.end());
    require(render.find("$library") == std::string::npos && render.find("\"spriteAnimation\":{\"version\":1") != std::string::npos);
    auto description = liberafx::draw::RenderDescription{};
    require(liberafx::draw::describeRender(loaded.rootRenderConfiguration.data(), loaded.rootRenderConfiguration.size(),
        description, false, nullptr) == liberafx::Result::Ok);
    require(!description.draws.empty() && description.draws[0].spriteAnimation.has_value());
    // A changed payload no longer matches its key; a changed key names no entry.
    const auto payloadAt = find(fixture, "{\"version\":1,\"partCount\"");
    require(payloadAt < fixture.size() && payloadAt >= 20);
    auto corrupted = fixture;
    corrupted[payloadAt + 11] = static_cast<std::uint8_t>('2');
    require(liberafx::loadSpawnablePackage(corrupted.data(), corrupted.size(), loaded) == liberafx::Result::InvalidBinary);
    corrupted = fixture;
    corrupted[payloadAt - 20] ^= 1u;
    require(liberafx::loadSpawnablePackage(corrupted.data(), corrupted.size(), loaded) == liberafx::Result::InvalidBinary);
    return 0;
}
