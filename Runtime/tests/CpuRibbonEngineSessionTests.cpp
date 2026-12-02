#include "liberafx/internal/LbCpuRibbonEngineSessionInternal.h"
#include "liberafx/internal/LbCpuSpriteTopologyPackageInternal.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace liberafx;
using namespace liberafx::topology;
using namespace liberafx::topology::internal;

void require(bool condition)
{
    if (!condition)
    {
        throw std::runtime_error("Private CPU Ribbon session fixture failed.");
    }
}

auto read32(const std::vector<std::uint8_t>& bytes, std::size_t offset) -> std::uint32_t
{
    require(offset <= bytes.size() && bytes.size() - offset >= 4);
    auto value = std::uint32_t{};
    for (auto index = std::size_t{}; index < 4; ++index)
    {
        value |= static_cast<std::uint32_t>(bytes[offset + index]) << (8 * index);
    }
    return value;
}

void put(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint64_t value, std::size_t count)
{
    require(offset <= bytes.size() && bytes.size() - offset >= count);
    for (auto index = std::size_t{}; index < count; ++index)
    {
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (8 * index));
    }
}

void append32(std::vector<std::uint8_t>& bytes, std::uint32_t value)
{
    const auto offset = bytes.size();
    bytes.resize(offset + 4);
    put(bytes, offset, value, 4);
}

void appendDouble(std::vector<std::uint8_t>& bytes, double value)
{
    auto bits = std::uint64_t{};
    std::memcpy(&bits, &value, sizeof(value));
    const auto offset = bytes.size();
    bytes.resize(offset + 8);
    put(bytes, offset, bits, 8);
}

void appendString(std::vector<std::uint8_t>& bytes, const char* text)
{
    const auto size = std::strlen(text);
    append32(bytes, static_cast<std::uint32_t>(size));
    bytes.insert(bytes.end(), text, text + size);
}

auto fixture(const std::vector<std::uint8_t>& input, bool unity, bool trail, std::uint32_t flags,
    std::array<std::uint8_t, 16>& project, bool diagnostic = false,
    const char* engineOverride = nullptr, const char* bindingOverride = nullptr,
    const char* contractOverride = nullptr) -> std::vector<std::uint8_t>
{
    require(input.size() >= 32);
    const auto offset = std::size_t{32} + read32(input, 24);
    require(offset <= input.size() && input.size() - offset >= 92 &&
        std::memcmp(input.data() + offset, "LFRD", 4) == 0);
    auto bytes = std::vector<std::uint8_t>(input.begin(), input.begin() + offset + 92);
    std::copy_n(bytes.data() + offset + 64, project.size(), project.data());
    put(bytes, offset + 4, diagnostic ? (trail ? 15 : 14) : (trail ? 13 : 12), 2);
    put(bytes, offset + 8, trail ? 2 : 1, 4);
    put(bytes, offset + 12, flags, 4);
    put(bytes, offset + 80, 1, 4);
    appendString(bytes, engineOverride ? engineOverride : unity ? "Unity" : "Godot");
    appendString(bytes, bindingOverride ? bindingOverride :
        unity ? "unity.asset-guid-local-id.v1" : "godot.res-path.v1");
    appendString(bytes, unity ? "00000000-0000-0000-0000-000000000001:1" : "res://fixture.tres");
    appendString(bytes, contractOverride ? contractOverride : diagnostic
        ? (unity ? "unity.cpu-vertex-color-diagnostic-v1" : "godot.cpu-vertex-color-diagnostic-v1")
        : (unity ? "unity.cpu-unlit-translucent-rgba-uv0-v1" : "godot.cpu-unlit-translucent-rgba-uv0-v1"));
    if (flags & 2)
    {
        append32(bytes, 1);
        for (auto value : {0.0, 1.0, 0.0, 0.0, 1.0 / 3.0, 1.0 / 3.0})
        {
            appendDouble(bytes, value);
        }
        append32(bytes, 1);
    }
    if (flags & 4)
    {
        for (auto value : {0.5, 1.0, -2.0, 0.25})
        {
            appendDouble(bytes, value);
        }
    }
    if (trail)
    {
        append32(bytes, 4);
        append32(bytes, 8);
        appendDouble(bytes, 0.1);
    }
    put(bytes, offset - 4, bytes.size() - offset, 4);
    put(bytes, 8, bytes.size(), 8);
    return bytes;
}

void checkSpriteCarrierParser(const std::vector<std::uint8_t>& input)
{
    const auto baseSize = read32(input, 24);
    const auto originalDescriptor = std::size_t{32} + baseSize;
    require(originalDescriptor <= input.size() && input.size() - originalDescriptor >= 92);
    auto bytes = std::vector<std::uint8_t>(input.begin(), input.begin() + 28 + baseSize);
    append32(bytes, 60);
    const auto section = bytes.size();
    bytes.resize(section + 60);
    std::memcpy(bytes.data() + section, "LFSA", 4);
    put(bytes, section + 4, 1, 2);
    std::copy_n(input.data() + originalDescriptor + 16, 32, bytes.data() + section + 8);
    put(bytes, section + 40, 1, 4);
    put(bytes, section + 44, 1, 1);
    put(bytes, section + 45, 1, 1);
    put(bytes, section + 46, 2, 1);
    put(bytes, section + 47, 1, 1);
    put(bytes, section + 48, 1, 1);
    put(bytes, section + 49, 0, 1);
    put(bytes, section + 52, 65792, 8);
    put(bytes, 4, 16, 2);
    put(bytes, 8, bytes.size(), 8);
    put(bytes, 16, 1, 4);
    auto package = SpawnablePackage{};
    auto descriptor = CpuSpriteTopologyDescriptor{};
    auto basePackage = SpawnablePackage{};
    require(loadSpawnablePackage(input.data() + 28, baseSize, basePackage) == Result::Ok);
    if (basePackage.cpuPrograms.size() < 28 || read32(basePackage.cpuPrograms, 24) > 256)
    {
        require(parseCpuSpriteTopologyPackage(bytes.data(), bytes.size(), package, descriptor) != Result::Ok);
        return;
    }
    require(parseCpuSpriteTopologyPackage(bytes.data(), bytes.size(), package, descriptor) == Result::Ok &&
        descriptor.schemaVersion == 1 &&
        descriptor.operation.direction == Direction::Either &&
        descriptor.operation.aggregate == Aggregate::Average &&
        descriptor.operation.empty == EmptyNeighbors::KeepInput &&
        descriptor.operation.self == CpuTopologySelf::Exclude &&
        descriptor.operation.budget == 65792);
    // This parser deliberately does not accept/validate the Ribbon fixture's
    // empty scene as UE Sprite playback. That is an adapter responsibility.
    auto oldPackage = SpawnablePackage{};
    require(loadSpawnablePackage(bytes.data(), bytes.size(), oldPackage) == Result::UnsupportedBinary);
    require(basePackage.cpuPrograms.size() >= 56);
    const auto cpuStart = std::search(bytes.begin() + 28, bytes.begin() + 28 + baseSize,
        basePackage.cpuPrograms.begin(), basePackage.cpuPrograms.end());
    require(cpuStart != bytes.begin() + 28 + baseSize);
    const auto cpuOffset = static_cast<std::size_t>(cpuStart - bytes.begin());
    auto warmup = bytes;
    put(warmup, cpuOffset + 48, std::uint64_t{0x3ff0000000000000ULL}, 8);
    auto rejectedWarmup = SpawnablePackage{};
    auto rejectedContract = CpuSpriteTopologyDescriptor{};
    require(parseCpuSpriteTopologyPackage(warmup.data(), warmup.size(),
        rejectedWarmup, rejectedContract) == Result::UnsupportedBinary);
    put(warmup, cpuOffset + 48, std::uint64_t{0x8000000000000000ULL}, 8);
    require(parseCpuSpriteTopologyPackage(warmup.data(), warmup.size(),
        rejectedWarmup, rejectedContract) == Result::Ok);
    auto external = bytes;
    external.resize(external.size() + 48);
    put(external, section + 4, 2, 2);
    put(external, section - 4, 108, 4);
    put(external, 8, external.size(), 8);
    external[section + 60] = 1;
    external[section + 76] = 2;
    external[section + 92] = 3;
    auto externalPackage = SpawnablePackage{};
    auto externalDescriptor = CpuSpriteTopologyDescriptor{};
    require(parseCpuSpriteTopologyPackage(external.data(), external.size(),
        externalPackage, externalDescriptor) == Result::Ok &&
        externalDescriptor.schemaVersion == 2 && externalDescriptor.projectId[0] == 1 &&
        externalDescriptor.textureResourceId[0] == 2 &&
        externalDescriptor.materialResourceId[0] == 3);
    for (const auto offset : {60u, 76u, 92u})
    {
        auto invalid = external;
        invalid[section + offset] = 0;
        require(parseCpuSpriteTopologyPackage(invalid.data(), invalid.size(),
            externalPackage, externalDescriptor) != Result::Ok);
    }
    auto duplicateResource = external;
    duplicateResource[section + 92] = 2;
    require(parseCpuSpriteTopologyPackage(duplicateResource.data(), duplicateResource.size(),
        externalPackage, externalDescriptor) != Result::Ok);
    auto wrongLength = external;
    put(wrongLength, section + 4, 1, 2);
    require(parseCpuSpriteTopologyPackage(wrongLength.data(), wrongLength.size(),
        externalPackage, externalDescriptor) != Result::Ok);
    wrongLength = bytes;
    put(wrongLength, section + 4, 2, 2);
    require(parseCpuSpriteTopologyPackage(wrongLength.data(), wrongLength.size(),
        externalPackage, externalDescriptor) != Result::Ok);
    for (const auto offset : {40u, 44u, 45u, 46u, 47u, 48u, 49u, 50u, 52u})
    {
        auto invalid = bytes;
        if (offset == 52)
        {
            put(invalid, section + offset, 0, 8);
        }
        else
        {
            put(invalid, section + offset, 255, 1);
        }
        auto rejected = SpawnablePackage{};
        auto contract = CpuSpriteTopologyDescriptor{};
        require(parseCpuSpriteTopologyPackage(invalid.data(), invalid.size(), rejected, contract) != Result::Ok);
    }
    auto truncated = bytes;
    truncated.pop_back();
    require(parseCpuSpriteTopologyPackage(truncated.data(), truncated.size(), package, descriptor) != Result::Ok);
}

// LFRD 16: schema 2 layout + explicit Sprite renderer UUID + Sprite scene.
// Only the Unreal artifact reader accepts it; the scene stays opaque here.
void checkSharedSpriteArtifactParser(const std::vector<std::uint8_t>& input)
{
    const auto offset = std::size_t{32} + read32(input, 24);
    require(offset <= input.size() && input.size() - offset >= 92);
    auto project = std::array<std::uint8_t, 16>{};
    std::copy_n(input.data() + offset + 64, project.size(), project.data());
    auto plainPackage = SpawnablePackage{};
    auto plain = CpuRibbonPackageDescriptor{};
    if (loadCpuRibbonPrivatePackage(input.data(), input.size(), "Unreal", "unreal.object-path",
        project.data(), plainPackage, plain) != Result::Ok || plain.schemaVersion != 2)
    {
        return;
    }
    require(loadCpuRibbonUnrealArtifactPackage(input.data(), input.size(), "Unreal", "unreal.object-path",
        project.data(), plainPackage, plain) == Result::Ok && plain.schemaVersion == 2 &&
        !plain.sharedSprite && plain.spriteScene.empty());
    const auto build = [&](std::uint8_t spriteFirst, const std::string& scene, std::uint32_t flags) {
        auto bytes = input;
        put(bytes, offset + 4, 16, 2);
        put(bytes, offset + 12, flags, 4);
        auto sprite = std::array<std::uint8_t, 16>{};
        sprite.fill(0x5a);
        sprite[0] = spriteFirst;
        bytes.insert(bytes.end(), sprite.begin(), sprite.end());
        append32(bytes, static_cast<std::uint32_t>(scene.size()));
        bytes.insert(bytes.end(), scene.begin(), scene.end());
        put(bytes, offset - 4, bytes.size() - offset, 4);
        put(bytes, 8, bytes.size(), 8);
        return bytes;
    };
    const auto scene = std::string{"{\"type\":\"render_config\"}"};
    const auto shared = build(1, scene, 0);
    auto package = SpawnablePackage{};
    auto descriptor = CpuRibbonPackageDescriptor{};
    require(loadCpuRibbonUnrealArtifactPackage(shared.data(), shared.size(), "Unreal", "unreal.object-path",
        project.data(), package, descriptor) == Result::Ok && descriptor.schemaVersion == 16 &&
        descriptor.sharedSprite && descriptor.spriteRendererId[0] == 1 &&
        descriptor.spriteRendererId[1] == 0x5a && descriptor.spriteScene == scene &&
        descriptor.rendererId == plain.rendererId && descriptor.mode == RibbonMode::Single);
    // The ordinary private reader must not ignore the Sprite consumer.
    require(loadCpuRibbonPrivatePackage(shared.data(), shared.size(), "Unreal", "unreal.object-path",
        project.data(), package, descriptor) != Result::Ok);
    require(loadCpuRibbonColorPreviewPackage(shared.data(), shared.size(), "Unreal", "unreal.object-path",
        project.data(), package, descriptor) != Result::Ok);
    require(loadCpuRibbonEngineMaterialPackage(shared.data(), shared.size(), "Unreal", "unreal.object-path",
        project.data(), package, descriptor) != Result::Ok);
    auto sameRenderer = shared;
    const auto spriteOffset = shared.size() - scene.size() - 4 - 16;
    std::copy_n(plain.rendererId.data(), 16, sameRenderer.data() + spriteOffset);
    auto zeroRenderer = shared;
    std::fill_n(zeroRenderer.data() + spriteOffset, 16, std::uint8_t{0});
    auto trailing = shared;
    trailing.push_back(0);
    put(trailing, offset - 4, trailing.size() - offset, 4);
    put(trailing, 8, trailing.size(), 8);
    auto truncated = shared;
    truncated.pop_back();
    put(truncated, offset - 4, truncated.size() - offset, 4);
    put(truncated, 8, truncated.size(), 8);
    const auto rejected = {sameRenderer, zeroRenderer, trailing, truncated, build(1, std::string{}, 0),
        build(1, std::string(cpuRibbonSharedSpriteSceneMaxBytes + 1, 'x'), 0), build(1, scene, 8),
        build(1, scene, 4),
        build(1, std::string("a\0b", 3), 0)};
    for (const auto& bytes : rejected)
    {
        require(loadCpuRibbonUnrealArtifactPackage(bytes.data(), bytes.size(), "Unreal", "unreal.object-path",
            project.data(), package, descriptor) != Result::Ok);
    }
    // The Sprite reads particles, not Ribbon geometry: flag bit 0 keeps the
    // Cross Ribbon shape with the shared Sprite.
    const auto cross = build(1, scene, 1);
    require(loadCpuRibbonUnrealArtifactPackage(cross.data(), cross.size(), "Unreal", "unreal.object-path",
        project.data(), package, descriptor) == Result::Ok && descriptor.sharedSprite &&
        descriptor.mode == RibbonMode::Cross && !descriptor.trailEnabled);
    auto wrongProject = project;
    wrongProject[0] ^= 1;
    require(loadCpuRibbonUnrealArtifactPackage(shared.data(), shared.size(), "Unreal", "unreal.object-path",
        wrongProject.data(), package, descriptor) != Result::Ok);
}

void drain(CpuRibbonEngineSession& session)
{
    for (auto count = 0; count < 1024; ++count)
    {
        auto event = SpawnableHostEvent{};
        auto serial = std::uint64_t{};
        auto available = false;
        require(session.peekHostEvent(event, serial, available) == Result::Ok);
        if (!available)
        {
            break;
        }
        require(serial && session.acknowledgeHostEvent(serial) == Result::Ok);
        require(count != 1023);
    }
    auto event = NamedIoEvent{};
    auto serial = std::uint64_t{};
    auto available = false;
    require(session.peekGameIoEvent(event, serial, available) == Result::Ok && !available);
}
}

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cout << "SKIP: pass an isolated, UE private root CPU Ribbon material package.\n";
        return 77;
    }
    try
    {
        auto file = std::ifstream(argv[1], std::ios::binary);
        require(file.good());
        const auto input = std::vector<std::uint8_t>{
            std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
        checkSpriteCarrierParser(input);
        checkSharedSpriteArtifactParser(input);
        for (auto unity : {false, true})
        {
            const auto engine = unity ? "Unity" : "Godot";
            const auto binding = unity ? "unity.asset-guid-local-id.v1" : "godot.res-path.v1";
            for (auto diagnostic : {false, true})
            {
            for (auto trail : {false, true})
            {
                for (auto flags : {std::uint32_t{0}, std::uint32_t{1}, std::uint32_t{2},
                    std::uint32_t{3}, std::uint32_t{6}, std::uint32_t{7}})
                {
                    auto project = std::array<std::uint8_t, 16>{};
                    const auto bytes = fixture(input, unity, trail, flags, project, diagnostic);
                    auto session = std::unique_ptr<CpuRibbonEngineSession>{};
                    const auto basis = unity ? CoordinateBasis::unity() : CoordinateBasis::godot();
                    auto wrongProject = project;
                    wrongProject[0] ^= 1;
                    require(CpuRibbonEngineSession::create(bytes.data(), bytes.size(), engine, binding,
                        wrongProject.data(), basis, session, diagnostic) != Result::Ok && !session);
                    require(CpuRibbonEngineSession::create(bytes.data(), bytes.size(),
                        unity ? "Godot" : "Unity", unity ? "godot.res-path.v1" : "unity.asset-guid-local-id.v1",
                        project.data(), basis, session, diagnostic) != Result::Ok && !session);
                    require(CpuRibbonEngineSession::create(bytes.data(), bytes.size(), engine, binding,
                        project.data(), basis, session, !diagnostic) != Result::Ok && !session);
                    if (diagnostic)
                    {
                        // Pass expected engine and binding equal to the tampered
                        // values: matching caller metadata must not replace the
                        // hard-coded engine/binding/contract allowlist.
                        const auto badContract = fixture(input, unity, trail, flags, project, true,
                            nullptr, nullptr, "other.cpu-vertex-color-diagnostic-v1");
                        require(CpuRibbonEngineSession::create(badContract.data(), badContract.size(),
                            engine, binding, project.data(), basis, session, true) ==
                            Result::UnsupportedBinary && !session);
                        const auto foreignContract = fixture(input, unity, trail, flags, project, true,
                            nullptr, nullptr, unity ? "godot.cpu-vertex-color-diagnostic-v1" :
                                "unity.cpu-vertex-color-diagnostic-v1");
                        require(CpuRibbonEngineSession::create(foreignContract.data(), foreignContract.size(),
                            engine, binding, project.data(), basis, session, true) ==
                            Result::UnsupportedBinary && !session);
                        const auto materialContract = fixture(input, unity, trail, flags, project, true,
                            nullptr, nullptr, unity ? "unity.cpu-unlit-translucent-rgba-uv0-v1" :
                                "godot.cpu-unlit-translucent-rgba-uv0-v1");
                        require(CpuRibbonEngineSession::create(materialContract.data(), materialContract.size(),
                            engine, binding, project.data(), basis, session, true) ==
                            Result::UnsupportedBinary && !session);
                        const auto badBinding = fixture(input, unity, trail, flags, project, true,
                            nullptr, "other.binding.v1", nullptr);
                        require(CpuRibbonEngineSession::create(badBinding.data(), badBinding.size(),
                            engine, "other.binding.v1", project.data(), basis, session, true) ==
                            Result::UnsupportedBinary && !session);
                        const auto badEngine = fixture(input, unity, trail, flags, project, true,
                            "Other", nullptr, nullptr);
                        require(CpuRibbonEngineSession::create(badEngine.data(), badEngine.size(),
                            "Other", binding, project.data(), basis, session, true) ==
                            Result::UnsupportedBinary && !session);
                        auto invalid = bytes;
                        const auto descriptorOffset = std::size_t{32} + read32(invalid, 24);
                        put(invalid, descriptorOffset + 12, 4, 4); // Wave requires profile.
                        require(CpuRibbonEngineSession::create(invalid.data(), invalid.size(), engine, binding,
                            project.data(), basis, session, true) != Result::Ok && !session);
                        auto normal = SpawnablePackage{};
                        auto descriptor = CpuRibbonPackageDescriptor{};
                        require(loadSpawnablePackage(bytes.data(), bytes.size(), normal) != Result::Ok);
                        require(loadCpuRibbonColorPreviewPackage(bytes.data(), bytes.size(), engine, binding,
                            project.data(), normal, descriptor) != Result::Ok);
                    }
                    require(CpuRibbonEngineSession::create(bytes.data(), bytes.size(), engine, binding,
                        project.data(), basis, session, diagnostic) == Result::Ok && session);
                    require(session->descriptor().trailEnabled == trail &&
                        session->descriptor().waveEnabled == ((flags & 4) != 0) &&
                        session->vertexCapacity() == ((flags & 2) ? 10240u : 1024u));
                    auto vertices = std::vector<RenderVertex>(session->vertexCapacity());
                    auto indices = std::vector<std::uint32_t>(session->indexCapacity());
                    auto vertexCount = std::size_t{123}, indexCount = std::size_t{456};
                    auto stamp = CpuRibbonCpuStamp{};
                    auto draw = DrawCommand{};
                    require(session->advanceCopy(0, 0, 0, draw, vertices.data(), vertices.size(),
                        indices.data(), indices.size(), vertexCount, indexCount, stamp) ==
                        Result::InvalidArgument && !vertexCount && !indexCount && !stamp.copySerial);
                    draw.material.value = 1; // Opaque test token; no engine material is bound.
                    require(session->advanceCopy(0, 0, 0, draw, vertices.data(), vertices.size() - 1,
                        indices.data(), indices.size(), vertexCount, indexCount, stamp) ==
                        Result::InvalidArgument && !vertexCount && !indexCount && !stamp.copySerial);
                    require(session->advanceCopy(0, 0, 0, draw, vertices.data(), vertices.size(),
                        indices.data(), indices.size(), vertexCount, indexCount, stamp) == Result::Ok);
                    require(stamp.copySerial && vertexCount <= vertices.size() &&
                        indexCount <= indices.size() && indexCount % 3 == 0);
                    drain(*session);
                    require(session->advanceCopy(1, .016, .016, draw, vertices.data(), vertices.size(),
                        indices.data(), indices.size(), vertexCount, indexCount, stamp) == Result::Ok);
                    drain(*session);
                    auto shutdown = Result::NotReady;
                    require(session->close(shutdown) == Result::Ok);
                    require(session->advanceCopy(0, .032, .016, draw, vertices.data(), vertices.size(),
                        indices.data(), indices.size(), vertexCount, indexCount, stamp) == Result::NotReady);
                }
            }
            }
        }
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
