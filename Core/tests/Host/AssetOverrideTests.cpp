// #141 Tune while playing: the asset override registry (liberafx/engine/Host/LbAssetOverrides.h) and the Live Game
// endpoint's "asset-override" / "asset-revoke" / "asset-revoke-all" operations, with a fake engine.
//   liberafx_asset_override_tests [fixture root]   (the fixture root adds compiler packages with engine assets)
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Package/LbJson.h"
#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Live/LbLiveGame.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

using namespace liberafx;
using namespace liberafx::host;

namespace {

void put(std::uint8_t* destination, std::uint64_t value, int size)
{
    for (auto index = 0; index < size; ++index) destination[index] = static_cast<std::uint8_t>(value >> (index * 8));
}

// Header (24) + target engine + an empty package body (the bytes of InteropPackageInfoTests).
auto package(const char* engine) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(66, 0);
    std::memcpy(bytes.data(), "LFXP", 4);
    put(bytes.data() + 4, formatVersions::kLbSpawnablePackageBinary, 2);
    put(bytes.data() + 6, 24, 2);
    put(bytes.data() + 16, formatVersions::kLbSpawnablePackage, 4);
    const auto length = std::strlen(engine);
    put(bytes.data() + 24, length, 4);
    bytes.insert(bytes.begin() + 28, engine, engine + length);
    put(bytes.data() + 8, bytes.size(), 8);
    return bytes;
}

auto id(std::uint8_t seed) -> AssetId
{
    auto result = AssetId{};
    for (std::size_t index = 0; index < result.size(); ++index) result[index] = static_cast<std::uint8_t>(seed + index);
    return result;
}

auto stamp(const std::vector<std::uint8_t>& bytes, const AssetId& asset) -> std::vector<std::uint8_t>
{
    auto out = std::vector<std::uint8_t>{};
    require(withAssetId(bytes.data(), bytes.size(), asset, out) == Result::Ok);
    return out;
}

auto readFile(const std::filesystem::path& path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

auto base64(const std::vector<std::uint8_t>& bytes) -> std::string
{
    static const char* digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    auto out = std::string{};
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        const auto rest = bytes.size() - i;
        const auto value = (std::uint32_t{bytes[i]} << 16) | (rest > 1 ? std::uint32_t{bytes[i + 1]} << 8 : 0u) |
            (rest > 2 ? std::uint32_t{bytes[i + 2]} : 0u);
        out += digits[(value >> 18) & 63];
        out += digits[(value >> 12) & 63];
        out += rest > 1 ? digits[(value >> 6) & 63] : '=';
        out += rest > 2 ? digits[value & 63] : '=';
    }
    return out;
}

void identity()
{
    const auto plain = package("");
    auto asset = id(1);
    require(packageAssetId(plain.data(), plain.size(), asset) == Result::Ok && asset == AssetId{});
    const auto stamped = stamp(plain, id(0x41));
    require(stamped.size() == plain.size() + 16 && stamped[20] == kLbPackageHeaderAssetId);
    require(packageAssetId(stamped.data(), stamped.size(), asset) == Result::Ok && asset == id(0x41));
    auto loaded = SpawnablePackage{};
    require(loadSpawnablePackage(stamped.data(), stamped.size(), loaded) == Result::Ok && loaded.assetId == id(0x41));
    // Restamping replaces the identity; a zero identity removes it again.
    require(stamp(stamped, id(7)).size() == stamped.size() && stamp(stamped, AssetId{}) == plain);
    // An all-zero trailer, an unknown header flag and a flag without the trailer are malformed.
    auto zero = stamped;
    std::fill(zero.end() - 16, zero.end(), std::uint8_t{0});
    require(loadSpawnablePackage(zero.data(), zero.size(), loaded) == Result::InvalidBinary);
    auto unknown = plain;
    unknown[23] = 0x80; // no such flag
    require(loadSpawnablePackage(unknown.data(), unknown.size(), loaded) == Result::InvalidBinary &&
        packageAssetId(unknown.data(), unknown.size(), asset) == Result::InvalidBinary);
    auto flagged = plain;
    flagged[20] = 1;
    require(loadSpawnablePackage(flagged.data(), flagged.size(), loaded) == Result::InvalidBinary);
    // Text: the editor's Guid "D" form of the same big-endian bytes.
    require(assetIdText(id(0x41)) == "41424344-4546-4748-494a-4b4c4d4e4f50");
    require(parseAssetId("41424344-4546-4748-494A-4b4c4d4e4f50", asset) && asset == id(0x41));
    require(!parseAssetId("41424344-4546-4748-494a-4b4c4d4e4f5", asset) &&
        !parseAssetId("41424344x4546-4748-494a-4b4c4d4e4f50", asset));
}

void registry()
{
    auto overrides = AssetOverrideRegistry{};
    auto asset = AssetId{};
    auto error = std::string{};
    const auto original = stamp(package(""), id(0x10));   // what the game's asset holds
    const auto transferred = stamp(package("Test"), id(0x10)); // the editor's new version of the same asset
    require(overrides.size() == 0 && !overrides.find(original.data(), original.size()));

    // The checks of any .lfxp: loads, names this engine (or none), carries an identity, within limits.
    require(overrides.add(nullptr, 0, "Test", "", {}, asset, error) == Result::InvalidArgument);
    const auto other = stamp(package("Other"), id(0x10));
    require(overrides.add(other.data(), other.size(), "Test", "", {}, asset, error) == Result::UnsupportedBinary &&
        error.find("Other") != std::string::npos);
    const auto anonymous = package("Test");
    require(overrides.add(anonymous.data(), anonymous.size(), "Test", "", {}, asset, error) == Result::InvalidArgument &&
        error.find("asset identity") != std::string::npos);
    auto truncated = transferred;
    truncated.pop_back();
    require(overrides.add(truncated.data(), truncated.size(), "Test", "", {}, asset, error) == Result::InvalidBinary);
    require(overrides.size() == 0 && overrides.revision() == 0);

    require(overrides.add(transferred.data(), transferred.size(), "Test", "magic.fire", {}, asset, error) == Result::Ok &&
        asset == id(0x10) && error.empty());
    require(overrides.size() == 1 && overrides.revision() == 1);
    // The engine asks with its own asset's bytes and gets the transferred package.
    auto found = overrides.find(original.data(), original.size());
    require(found && found->bytes == transferred && found->label == "magic.fire" && found->revision == 1);
    require(overrides.find(id(0x10)) == found && !overrides.find(id(0x20)));
    const auto unrelated = package("");
    require(!overrides.find(unrelated.data(), unrelated.size()));
    // A second transfer of the same asset replaces it; a host holding the old shared package keeps it.
    require(overrides.add(original.data(), original.size(), "Test", "magic.fire", {}, asset, error) == Result::Ok);
    require(overrides.size() == 1 && overrides.revision() == 2 && found->bytes == transferred);
    require(overrides.find(id(0x10))->bytes == original && overrides.list().at(0).byteCount == original.size());

    require(overrides.revoke(id(0x20)) == Result::NodeNotFound && overrides.revision() == 2);
    require(overrides.revoke(id(0x10)) == Result::Ok && overrides.size() == 0 && overrides.revision() == 3);
    require(!overrides.find(original.data(), original.size()) && overrides.revokeAll() == 0);

    // Count limit; revokeAll.
    for (auto index = 0u; index < kLbAssetOverrideMaxCount; ++index) {
        const auto bytes = stamp(package(""), id(static_cast<std::uint8_t>(0x80 + index)));
        require(overrides.add(bytes.data(), bytes.size(), "Test", "", {}, asset, error) == Result::Ok);
    }
    const auto extra = stamp(package(""), id(0x01));
    require(overrides.add(extra.data(), extra.size(), "Test", "", {}, asset, error) == Result::QueueRejected);
    require(overrides.revokeAll() == kLbAssetOverrideMaxCount && overrides.size() == 0);
}

// A compiler package with engine assets (a model renderer drawing an engine mesh): the asset check refuses it when
// the game lacks one.
void engineAssets(const std::filesystem::path& fixtures)
{
    const auto cube = readFile(fixtures / "model-draw" / "Cube.lfxp");
    require(!cube.empty());
    auto references = std::vector<EngineAssetReference>{};
    auto error = std::string{};
    require(packageEngineAssets(cube.data(), cube.size(), references, &error) == Result::Ok);
    require(!references.empty());
    auto models = 0;
    for (const auto& reference : references) {
        require(!reference.path.empty() && reference.path.rfind("builtin:", 0) != 0);
        if (reference.kind == EngineAssetKind::Model) ++models;
    }
    require(models >= 1);
    auto package = SpawnablePackage{};
    require(loadSpawnablePackage(cube.data(), cube.size(), package) == Result::Ok);
    const auto cubeAssets = references.size();
    const auto stamped = stamp(cube, id(0x30));
    auto overrides = AssetOverrideRegistry{};
    auto asset = AssetId{};
    auto asked = std::size_t{};
    const auto missing = references.front().path;
    auto lacks = [&](EngineAssetKind, std::string_view path) { ++asked; return path != missing; };
    require(overrides.add(stamped.data(), stamped.size(), package.targetEngine, "", lacks, asset, error) ==
        Result::NodeNotFound && error.find(missing) != std::string::npos && overrides.size() == 0);
    // #647: what a game project may import, in every engine.
    require(packageMayBeImported(cube.data(), cube.size(), package.targetEngine, error) == Result::Ok && error.empty());
    require(packageMayBeImported(cube.data(), cube.size() - 1, package.targetEngine, error) != Result::Ok && !error.empty());
    auto old = cube;
    old[16] = 255; // another version
    require(packageMayBeImported(old.data(), old.size(), package.targetEngine, error) == Result::UnsupportedBinary &&
        error.find("another LIBERA FX version") != std::string::npos);
    require(packageMayBeImported(cube.data(), kLbMaxPackageBytes + 1, package.targetEngine, error) == Result::InvalidArgument &&
        error.find("512 MiB") != std::string::npos);
    const auto told = missingEngineAssets(package, lacks);
    require(told.find("'" + missing + "'") != std::string::npos && told.find("Bind it ") != std::string::npos);
    require(missingEngineAssets(package, [](EngineAssetKind, std::string_view) { return true; }).empty());
    asked = 0;
    auto has = [&](EngineAssetKind, std::string_view) { ++asked; return true; };
    require(overrides.add(stamped.data(), stamped.size(), package.targetEngine, "", has, asset, error) == Result::Ok &&
        asked == references.size());
    // A sample with GPU and CPU scopes lists without failing.
    const auto fountain = readFile(fixtures / "samples" / "CpuFountain.lfxp");
    if (!fountain.empty()) require(packageEngineAssets(fountain.data(), fountain.size(), references) == Result::Ok);
    std::printf("asset overrides: %zu engine asset(s) in model-draw/Cube.lfxp (target engine '%s')\n", cubeAssets,
        package.targetEngine.c_str());
}

struct FakePlayback final : LiveGamePlayback {
    auto finish(double) -> Result override { return Result::Ok; }
    auto finished() const -> bool override { return false; }
    auto renderCount() const -> std::uint32_t override { return 1; }
};

struct FakeEngine final : LiveGameEngine {
    int created = 0;
    std::string missing;
    auto create(const std::uint8_t*, std::size_t, bool, std::unique_ptr<LiveGamePlayback>& out, std::string&)
        -> Result override
    {
        ++created;
        out = std::make_unique<FakePlayback>();
        return Result::Ok;
    }
    auto hasAsset(EngineAssetKind, std::string_view path) -> bool override { return path != missing; }
};

auto readText(const std::filesystem::path& path) -> std::string
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

void endpoint(const std::filesystem::path& fixtures)
{
    auto device = std::random_device{};
    const auto root = std::filesystem::temp_directory_path() / ("liberafx-asset-" + std::to_string(device()));
    std::filesystem::create_directories(root);
    auto engine = FakeEngine{};
    auto overrides = AssetOverrideRegistry{};
    auto live = LiveGameSession::create();
    auto spool = LiveGameEndpoint{};
    const auto rootText = root.u8string();
    require(spool.open(std::string(rootText.begin(), rootText.end()), "Test", *live, 7, &overrides) == Result::Ok);
    const auto directory = std::filesystem::path(std::filesystem::u8path(spool.directory()));
    auto descriptor = json::Value{};
    require(json::parse(readText(directory / "endpoint.json"), descriptor) &&
        descriptor["assetOverride"].string() == "asset-override-v1");
    const auto session = std::string(descriptor["session"].string());
    auto send = [&](const std::string& body) {
        {
            auto file = std::ofstream(directory / "request.json.tmp", std::ios::binary);
            file << body;
        }
        std::filesystem::rename(directory / "request.json.tmp", directory / "request.json");
        for (auto frame = 0; frame < 4; ++frame) spool.pump(engine);
        auto response = json::Value{};
        require(json::parse(readText(directory / "response.json"), response));
        return response;
    };
    auto sequence = 0;
    auto command = [&](const std::string& rest) {
        return "{\"protocol\":1,\"session\":\"" + session + "\",\"sequence\":\"" + std::to_string(++sequence) + "\"," +
            rest + "}";
    };

    // A running instance of the session: overrides never touch it.
    auto response = send(command("\"operation\":\"create\",\"packageBase64\":\"AQID\",\"label\":\"Running\""));
    require(response["result"].string() == "Ok" && engine.created == 1);

    const auto transferred = stamp(package("Test"), id(0x50));
    response = send(command("\"operation\":\"asset-override\",\"label\":\"magic.fire\",\"packageBase64\":\"" +
        base64(transferred) + "\""));
    require(response["result"].string() == "Ok" && response["asset"].string() == assetIdText(id(0x50)));
    require(response["overrides"].size() == 1 && response["overrides"].at(0)["label"].string() == "magic.fire" &&
        response["overrides"].at(0)["bytes"].integer() == static_cast<std::int64_t>(transferred.size()) &&
        response["overrides"].at(0)["asset"].string() == assetIdText(id(0x50)));
    require(response["instances"].size() == 1 && engine.created == 1); // no playback made, none replaced
    require(overrides.find(id(0x50)) && overrides.find(id(0x50))->bytes == transferred);
    require(processAssetOverrides().size() == 0); // the endpoint used the registry it was given

    // Refusals: another engine's package, no identity, bad Base64, a missing engine asset.
    response = send(command("\"operation\":\"asset-override\",\"packageBase64\":\"" +
        base64(stamp(package("Other"), id(0x51))) + "\""));
    require(response["result"].string() == "UnsupportedBinary" && response["error"].string().find("Other") != std::string_view::npos &&
        response["asset"].isNull() && response["overrides"].size() == 1);
    response = send(command("\"operation\":\"asset-override\",\"packageBase64\":\"" + base64(package("Test")) + "\""));
    require(response["result"].string() == "InvalidArgument");
    require(send(command("\"operation\":\"asset-override\",\"packageBase64\":\"AQJ=\""))["result"].string() ==
        "InvalidArgument");
    const auto cube = fixtures.empty() ? std::vector<std::uint8_t>{} : readFile(fixtures / "model-draw" / "Cube.lfxp");
    if (!cube.empty()) {
        auto references = std::vector<EngineAssetReference>{};
        require(packageEngineAssets(cube.data(), cube.size(), references) == Result::Ok && !references.empty());
        auto loaded = SpawnablePackage{};
        require(loadSpawnablePackage(cube.data(), cube.size(), loaded) == Result::Ok);
        engine.missing = references.front().path;
        // The fixture names no engine, so the "Test" endpoint takes it; the game lacks its mesh.
        if (loaded.targetEngine.empty()) {
            response = send(command("\"operation\":\"asset-override\",\"packageBase64\":\"" + base64(stamp(cube, id(0x52))) +
                "\""));
            require(response["result"].string() == "NodeNotFound" &&
                response["error"].string().find(engine.missing) != std::string_view::npos && !overrides.find(id(0x52)));
            engine.missing.clear();
            response = send(command("\"operation\":\"asset-override\",\"packageBase64\":\"" + base64(stamp(cube, id(0x52))) +
                "\""));
            require(response["result"].string() == "Ok" && overrides.size() == 2);
        }
    }

    // Revoke: a malformed identity, an asset without override, then the real one; revoke-all.
    require(send(command("\"operation\":\"asset-revoke\",\"asset\":\"nope\""))["result"].string() == "InvalidArgument");
    response = send(command("\"operation\":\"asset-revoke\",\"asset\":\"" + assetIdText(id(0x51)) + "\""));
    require(response["result"].string() == "NodeNotFound");
    response = send(command("\"operation\":\"asset-revoke\",\"asset\":\"" + assetIdText(id(0x50)) + "\""));
    require(response["result"].string() == "Ok" && !overrides.find(id(0x50)));
    require(send(command("\"operation\":\"asset-override\",\"packageBase64\":\"" + base64(transferred) + "\""))
        ["result"].string() == "Ok");
    response = send(command("\"operation\":\"asset-revoke-all\""));
    require(response["result"].string() == "Ok" && response["overrides"].size() == 0 && overrides.size() == 0);

    // The debug lease guards asset operations like every other mutation.
    const auto owner = std::string(32, 'a');
    require(send(command("\"operation\":\"debug-attach\",\"debugOwner\":\"" + owner + "\""))["result"].string() == "Ok");
    require(send(command("\"operation\":\"asset-override\",\"packageBase64\":\"" + base64(transferred) + "\""))
        ["result"].string() == "InvalidHandle" && overrides.size() == 0);
    require(send(command("\"operation\":\"asset-override\",\"packageBase64\":\"" + base64(transferred) +
        "\",\"debugOwner\":\"" + owner + "\""))["result"].string() == "Ok");

    // Overrides outlive the connection: closing the endpoint and shutting the session down keeps them.
    spool.close();
    live->shutdown();
    require(overrides.size() == 1);
    auto error = std::error_code{};
    std::filesystem::remove_all(root, error);
}

} // namespace

int main(int argc, char** argv)
{
    const auto fixtures = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path{};
    identity();
    registry();
    // Given a fixture root, a missing package fails there instead of leaving the checks out (#305).
    if (!fixtures.empty()) engineAssets(fixtures);
    else std::puts("asset overrides: no fixture root, engine asset checks skipped");
    endpoint(fixtures);
    std::puts("asset overrides: registry, checks and spool operations");
    return 0;
}
