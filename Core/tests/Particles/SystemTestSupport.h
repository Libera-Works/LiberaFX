#pragma once
// A CPU particle system by itself, without a world: for tests that look into it or give it a program of their own.
#include "../../Source/Particles/LbCpuParticlesInternal.h"
#include <memory>
#include <utility>

namespace liberafx::cpu_particle_detail
{
// Loads the program and makes a system that runs it, as CpuParticleWorld::create does.
inline auto startSystem(std::shared_ptr<SystemProgram> program, std::unique_ptr<System> &out, bool batching, const CustomNodeDescriptor *registry = nullptr,
    std::size_t registryCount = 0) -> Result
{
    if (const auto loaded = program->load(registry, registryCount, batching); loaded != Result::Ok) return loaded;
    out = std::make_unique<System>();
    static_cast<SystemSettings &>(*out) = *program;
    return out->initialize(std::move(program), nullptr);
}
// The program of a system that startSystem made, to change it. Nobody else has it.
inline auto programOf(System &system) -> SystemProgram & { return const_cast<SystemProgram &>(*system.program); }
}
