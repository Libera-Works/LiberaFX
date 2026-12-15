#pragma once

#include "liberafx/LbDrawDescription.h"
#include "liberafx/LbRenderGraph.h"
#include "liberafx/LbRuntimeResult.h"
#include <cstddef>
#include <cstdint>

// #151 fix 2b (docs/design/cpu-particle-speed.md, "Fix 2b"): a CPU Sprite Renderer whose draw carries gpuRenderGraph
// draws through the engine's GPU sprite path. The engine reads the live CPU particles (RenderParticle) as for the CPU
// path, packs them here into the GPU particle layout and the program's CustomData words, uploads both and runs the GPU
// Render Graph, sort, sprite-instances and scene-writer chain. The packed values are the ones the CPU Render Graph
// evaluator reads for the same particle (only the precision changes, to float).
namespace liberafx {

// Words of one GPU particle (LiberaParticle: positionAge, velocityLifetime, color, sizeRotation, seedAlive; 80 bytes).
inline constexpr std::size_t kLbCpuSpriteGpuParticleWords = 20;

// Render Particle Seed of the CPU Render Graph: SplitMix64 of the particle ID, in [0, 1).
LIBERA_RUNTIME_CORE_API auto renderParticleSeed(std::uint64_t id) noexcept -> double;

// The CPU sprite instance random (system channel 19 of a non-procedural CPU sprite, the same in every engine).
LIBERA_RUNTIME_CORE_API auto cpuSpriteRandom01(std::uint64_t id) noexcept -> float;

// Packs count particles: particleWords gets kLbCpuSpriteGpuParticleWords words each (position, age, velocity, life,
// color, size, rotation, 0, then seedAlive = (0, 1, bits of the instance random, 0): randoms[index] when given (a
// procedural sprite's material value standard[3]), else cpuSpriteRandom01(id)); customWords gets
// program.customStride floats each (may be null when customStride is 0), filled from program.inputs. custom holds the
// particles' Particle Custom values, customSlots doubles each (the CPU evaluator's custom input). InvalidArgument when
// an input reads a custom slot at or past customSlots, or a buffer is missing.
LIBERA_RUNTIME_CORE_API auto packCpuSpriteGpuParticles(const draw::CpuSpriteGpuProgram& program,
    const RenderParticle* particles, std::size_t count, const double* custom, std::size_t customSlots,
    std::uint32_t* particleWords, float* customWords, const float* randoms = nullptr) noexcept -> Result;

} // namespace liberafx
