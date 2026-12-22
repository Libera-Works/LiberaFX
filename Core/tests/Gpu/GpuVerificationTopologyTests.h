#pragma once
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/Gpu/LbGpuVerificationTopology.h"

// CPU decoder/consumer tests with SYNTHETIC readback bytes. Engine tests must
// separately obtain their bytes from actual GPU buffers/fences.
inline auto verifyGpuLifecycleTopology() -> bool
{
    using liberafx::Result;
    using Geometry = liberafx::gpu::VerificationTopologyFrame;
    auto empty = std::array<std::uint8_t, 240>{};
    auto particles = empty;
    const auto put = [](auto& bytes, std::size_t offset, std::uint32_t value)
    {
        for (auto index = 0u; index < 4; ++index)
        {
            bytes[offset + index] = std::uint8_t(value >> (index * 8));
        }
    };
    const auto scalar = [&](auto& bytes, std::size_t offset, float value)
    {
        auto bits = std::uint32_t{};
        std::memcpy(&bits, &value, 4);
        put(bytes, offset, bits);
    };
    for (auto slot = 0u; slot < 3; ++slot)
    {
        auto particle = liberafx::gpu::LbGpuParticleValues{{float(slot), 0, 0}, {}, {0.25f, 1, 1, 1}, {1, 0}};
        particle.alive = slot < 2; // ID 3 is stillborn.
        liberafx::gpu::writeGpuParticle(particles.data(), slot, particle);
    }
    auto ids = std::array<std::uint32_t, 6>{1,0,2,0,3,0};
    auto plan = std::array<std::uint32_t, 3>{1,1,1};
    auto receipt = std::array<std::uint32_t, 9>{1,7,0,3,0,3,2,9,0};
    auto first = Geometry::Frame{};
    if (Geometry::prepare({}, empty.data(), particles.data(), ids.data(), plan.data(),
            3, 0, 3, 0, receipt, first) != Result::Ok || first->nodeCount() != 2 || first->edgeCount() != 1)
    {
        return false;
    }
    auto ribbon = Geometry::RibbonCopy{};
    if (first->copyRibbon(ribbon) != Result::Ok || ribbon.vertices.size() != 4 ||
        ribbon.indices.size() != 6 || ribbon.vertices[0].r != 0.25f)
    {
        return false;
    }
    // A valid topology can still be an unusable Ribbon: report the geometry
    // error without replacing the caller's prior CPU copy with empty success.
    auto collapsed = particles;
    scalar(collapsed, 80, 0);
    auto collapsedFrame = Geometry::Frame{};
    const auto keptVertex = ribbon.vertices[0];
    if (Geometry::prepare({}, empty.data(), collapsed.data(), ids.data(), plan.data(),
            3, 0, 3, 0, receipt, collapsedFrame) != Result::Ok ||
        collapsedFrame->copyRibbon(ribbon) == Result::Ok || ribbon.vertices.size() != 4 ||
        ribbon.indices.size() != 6 ||
        std::memcmp(&keptVertex, &ribbon.vertices[0], sizeof(keptVertex)) != 0)
    {
        return false;
    }
    auto nextParticles = particles;
    put(nextParticles, 2 * liberafx::gpu::kLbGpuParticleStrideBytes + liberafx::gpu::kLbGpuParticleAliveOffset, 1);
    ids[4] = 4;
    plan = {0,0,1};
    receipt = {1,7,0,4,0,1,5,10,0};
    auto second = Geometry::Frame{};
    if (Geometry::prepare(first, particles.data(), nextParticles.data(), ids.data(), plan.data(),
            3, 2, 1, 5, receipt, second) != Result::Ok ||
        second->nodeCount() != 3 || second->edgeCount() != 1 ||
        first->nodeCount() != 2 || first->edgeCount() != 1)
    {
        return false; // No reconnect across the dead birth-ID-3 tail.
    }
    auto wrong = particles;
    wrong[79] = 1; // Even dead/non-position source bytes must match its cohort.
    auto unchanged = first;
    if (Geometry::prepare(first, wrong.data(), nextParticles.data(), ids.data(), plan.data(),
            3, 2, 1, 5, receipt, unchanged) != Result::NotReady || unchanged != first)
    {
        return false;
    }
    plan[2] = 2;
    if (Geometry::prepare(first, particles.data(), nextParticles.data(), ids.data(), plan.data(),
            3, 2, 1, 5, receipt, unchanged) != Result::NotReady || unchanged != first)
    {
        return false;
    }
    plan[2] = 1;
    if (Geometry::prepare(first, particles.data(), nextParticles.data(), ids.data(), plan.data(),
            3, 2, 1, 2, receipt, unchanged) != Result::NotReady || unchanged != first)
    {
        return false; // Descriptor selector is not a recyclable slot index.
    }
    ids[5] = 0x80000000u;
    if (Geometry::prepare(first, particles.data(), nextParticles.data(), ids.data(), plan.data(),
            3, 2, 1, 5, receipt, unchanged) != Result::NotReady || unchanged != first)
    {
        return false; // No truncation of a 64-bit ID into the 63-bit domain.
    }
    ids[5] = 0;
    auto nonfinite = nextParticles;
    put(nonfinite, 0, 0x7fc00000u);
    if (Geometry::prepare(first, particles.data(), nonfinite.data(), ids.data(), plan.data(),
            3, 2, 1, 5, receipt, unchanged) == Result::Ok || unchanged != first)
    {
        return false;
    }
    ids[4] = 1;
    if (Geometry::prepare(first, particles.data(), nextParticles.data(), ids.data(), plan.data(),
            3, 2, 1, 5, receipt, unchanged) != Result::NotReady)
    {
        return false;
    }
    ids[4] = 4;
    ++receipt[1];
    if (Geometry::prepare(first, particles.data(), nextParticles.data(), ids.data(), plan.data(),
            3, 2, 1, 5, receipt, unchanged) != Result::NotReady)
    {
        return false;
    }
    // Source tail death removes incident edges, never joins its neighbors.
    auto dead = nextParticles;
    put(dead, liberafx::gpu::kLbGpuParticleStrideBytes + liberafx::gpu::kLbGpuParticleAliveOffset, 0);
    receipt = {1,7,0,4,0,0,6,11,0};
    plan = {0,0,0};
    auto third = Geometry::Frame{};
    return Geometry::prepare(second, nextParticles.data(), dead.data(), ids.data(), plan.data(),
        3, 0, 0, 6, receipt, third) == Result::Ok && third->nodeCount() == 2 && third->edgeCount() == 0;
}
