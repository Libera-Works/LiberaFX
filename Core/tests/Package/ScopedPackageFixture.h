#pragma once
// Small hand-built spawnable packages: a root Signal that spawns one child with a Life Time of 2 seconds.
#include "../Vm/ProgramFixture.h"
#include "liberafx/engine/Host/LbBuiltinSignals.h"
#include "liberafx/engine/Package/LbFormatVersions.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include <array>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace scoped_package_fixture {
using Id = std::array<std::uint8_t, 16>;

inline auto id(std::uint8_t value) -> Id { auto result = Id{}; result[15] = value; return result; }
inline void write32(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value)
{
    for (auto index = 0u; index < 4; ++index)
        bytes[offset + index] = static_cast<std::uint8_t>(value >> (index * 8));
}
inline auto binary(std::size_t count) -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>(16 + count * 256);
    std::memcpy(bytes.data(), "LFXB", 4);
    bytes[4] = 3; bytes[6] = 1; bytes[13] = 1;
    write32(bytes, 8, static_cast<std::uint32_t>(count));
    return bytes;
}
inline void constant(std::vector<std::uint8_t>& bytes, std::size_t index, const Id& node, double value)
{
    auto offset = 16 + index * 256;
    std::memcpy(bytes.data() + offset, node.data(), 16);
    bytes[offset + 16] = 1; bytes[offset + 17] = 1;
    write32(bytes, offset + 24, UINT32_MAX);
    write32(bytes, offset + 28, UINT32_MAX);
    std::memcpy(bytes.data() + offset + 32, &value, sizeof(value));
}
inline void signal(std::vector<std::uint8_t>& bytes, std::size_t index, const Id& node, const Id& type)
{
    auto offset = 16 + index * 256;
    std::memcpy(bytes.data() + offset, node.data(), 16);
    bytes[offset + 16] = 41; bytes[offset + 19] = 1;
    std::memcpy(bytes.data() + offset + 24, type.data(), 16);
    write32(bytes, offset + 40, 1);
    for (auto input = 0u; input < 4; ++input) {
        write32(bytes, offset + 48 + input * 8, UINT32_MAX);
        write32(bytes, offset + 208 + input * 4, UINT32_MAX);
    }
}
inline auto childBinary() -> std::vector<std::uint8_t>
{
    auto bytes = binary(2);
    constant(bytes, 0, id(1), 2);
    signal(bytes, 1, id(2), liberafx::kLbSignalPassthroughTypeId);
    return bytes;
}
inline auto package(bool delayedRoute = false, double delaySeconds = 10) -> liberafx::SpawnablePackage
{
    auto result = liberafx::SpawnablePackage{};
    result.packageVersion = liberafx::formatVersions::kLbSpawnablePackage;
    result.autoDestroyWhenIdle = false;
    result.parentBytecode = binary(delayedRoute ? 2 : 1);
    signal(result.parentBytecode, 0, id(42), id(77));
    if (delayedRoute) constant(result.parentBytecode, 1, id(5), delaySeconds);
    result.onStartNodeId = id(42);
    auto child = liberafx::SpawnablePackageTemplate{};
    child.containerId = id(42);
    child.signalTypeId = id(77);
    child.bytecode = childBinary();
    auto lifecycle = liberafx::SpawnablePackageLifecycle{};
    lifecycle.lifeNodeId = id(1);
    child.lifecycle = lifecycle;
    auto output = liberafx::SpawnablePackageSignalPort{};
    output.portId = "request-observed";
    output.templateNodeId = id(2);
    child.signalOutputs = std::vector<liberafx::SpawnablePackageSignalPort>{output};
    child.bytecode = runtime_test_fixture::promoteSimpleProgram(child.bytecode);
    result.templates.push_back(std::move(child));
    if (delayedRoute) {
        auto route = liberafx::SpawnablePackageDestroyRoute{};
        route.sourceContainerId = id(42);
        route.targetContainerId = id(42);
        route.delayNodeId = id(5);
        result.destroyRoutes.push_back(route);
    }
    result.parentBytecode = runtime_test_fixture::promoteSimpleProgram(result.parentBytecode);
    return result;
}

inline auto cpuParticlePayload() -> std::vector<std::uint8_t>
{
    auto bytes = std::vector<std::uint8_t>{};
    auto append32 = [&](std::uint32_t value) {
        const auto offset = bytes.size();
        bytes.resize(offset + 4);
        write32(bytes, offset, value);
    };
    auto appendNumber = [&](double value) {
        auto bits = std::uint64_t{};
        std::memcpy(&bits, &value, sizeof(bits));
        for (auto index = 0u; index < 8; ++index)
        {
            bytes.push_back(static_cast<std::uint8_t>(bits >> (index * 8)));
        }
    };
    append32(liberafx::formatVersions::kLbCpuParticlePackage);
    append32(1);
    bytes.resize(24, 0);
    bytes[8] = 1;
    append32(4);
    append32(1234);
    append32(32);
    appendNumber(0);
    append32(1);
    appendNumber(0);
    bytes.resize(bytes.size() + 16, 0);
    append32(0);
    append32(0);
    bytes.resize(bytes.size() + 16, 0); // No rate source.
    append32(0);
    bytes.push_back(1); // Emission can continue.
    for (auto stage = 0u; stage < 2; ++stage)
    {
        bytes.resize(bytes.size() + 16, 0);
        auto program = runtime_test_fixture::promoteSimpleProgram(binary(0));
        append32(static_cast<std::uint32_t>(program.size()));
        bytes.insert(bytes.end(), program.begin(), program.end());
        append32(0);
    }
    append32(0); // No tags.
    bytes.push_back(0); // No Draw Matrix rows.
    append32(0xffffffffu); // No Rotation channel (#127).
    append32(0xffffffffu); // No Orientation channel (#127).
    append32(0); // No Constraint (#469).
    append32(0); // No Fields.
    append32(0); // No Point Set table.
    append32(0); // No Local Fields (#120).
    return bytes;
}

inline auto topologyChildPackage(bool delayedRoute = false, double delaySeconds = 10) -> liberafx::SpawnablePackage
{
    // Construct the current package model directly; this is a synthetic
    // fixture and does not exercise the compiler or binary package reader.
    auto result = package(delayedRoute, delaySeconds);
    result.packageVersion = liberafx::formatVersions::kLbSpawnablePackage;
    result.templates[0].cpuPrograms = cpuParticlePayload();
    return result;
}
} // namespace scoped_package_fixture
