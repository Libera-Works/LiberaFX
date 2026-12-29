#pragma once

#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include <cstddef>
#include <cstdint>

// #151 fix 2b (docs/design/cpu-particle-speed.md, "Fix 2b"): a CPU Sprite Renderer whose draw carries gpuRenderGraph
// draws through the engine's GPU sprite path. The engine reads the live CPU particles (RenderParticle) as for the CPU
// path, packs them here into the rows the program reads and the program's CustomData words, uploads both and runs the GPU
// Render Graph, sort, sprite-instances and scene-writer chain. The packed values are the ones the CPU Render Graph
// evaluator reads for the same particle (only the precision changes, to float).
namespace liberafx {

// Render Particle Seed of the CPU Render Graph: SplitMix64 of the particle ID, in [0, 1).
LIBERA_RUNTIME_CORE_API auto renderParticleSeed(std::uint64_t id) noexcept -> double;

// The CPU sprite instance random (system channel 19 of a non-procedural CPU sprite, the same in every engine).
inline auto cpuSpriteRandom01(std::uint64_t id) noexcept -> float
{
    auto x = id * 0x9E3779B97F4A7C15ull;
    x ^= x >> 31;
    return static_cast<float>((x >> 40) & 0xFFFFFFu) / 16777215.0f;
}

// Packs count particles: particleWords gets gpu::gpuParticleWords(program.particleLayout) words each (Layout.json, upload: the
// rows the packet reads; the place of the seed holds the instance random: randoms[index] when given (a procedural sprite's
// material value standard[3]), else cpuSpriteRandom01(id)); customWords gets
// program.customStride floats each (may be null when customStride is 0), filled from program.inputs. custom holds the
// particles' Particle Custom values, customSlots doubles each (the CPU evaluator's custom input). InvalidArgument when
// an input reads a custom slot at or past customSlots, or a buffer is missing.
LIBERA_RUNTIME_CORE_API auto packCpuSpriteGpuParticles(const draw::CpuSpriteGpuProgram& program,
    const RenderParticle* particles, std::size_t count, const double* custom, std::size_t customSlots,
    std::uint32_t* particleWords, float* customWords, const float* randoms = nullptr) noexcept -> Result;

// #394: the same straight from the particles' columns, in one pass, with what the engine wants to know about them
// (SpawnableHost::cpuParticleReadSprites). The bits are those of cpuParticleReadRender and packCpuSpriteGpuParticles.
struct CpuSpriteGpuBox;
struct CpuSpriteUpload final {
    const draw::CpuSpriteGpuProgram* program = nullptr;
    std::size_t customSlots = 0;        // the Render Graph's Particle Custom slots; an input past them is an InvalidArgument
    std::uint32_t* particles = nullptr; // as particleWords and customWords above
    float* custom = nullptr;
    bool materialRandoms = false;       // the instance random is the material value standard[3]
    // Null: not asked for. The box grows by the positions through rows (cpuSpriteGpuPositionBox), the diagonal by the particle
    // sizes (cpuSpriteGpuSizeReach).
    const double* rows = nullptr;
    CpuSpriteGpuBox* box = nullptr;
    double* diagonal = nullptr;
};

// Auto bounds of a CPU sprite drawn on the GPU (docs/design/cpu-particle-speed.md, "Bounds"), when its program's
// positionSource says the drawn Position is the particle position (through the Draw Matrix or not): the box of the
// current frame's CPU positions, grown by how far the drawn sprites reach past them (their size, rotation and sprite
// parts), which the engine measures from a download of the drawn instances a frame or two late.
struct CpuSpriteGpuBox final {
    double min[3]{};
    double max[3]{};
    bool valid = false;
};

// The box of the particles' positions through rows (3 x 4, row-major, column vectors: rows[r * 4 + 3] is the
// translation): the engine's instance space. Non-finite positions are skipped; invalid without a finite one.
LIBERA_RUNTIME_CORE_API auto cpuSpriteGpuPositionBox(const RenderParticle* particles, std::size_t count,
    const double rows[12]) noexcept -> CpuSpriteGpuBox;

// How far the drawn instances reach outside positions (the position box of the frame they were drawn from), the
// largest distance along any axis: each instance is 16 floats, rows 0-2 of its matrix (axes X, Y, Z, then the origin,
// in the space of positions) and its colour, and places the mesh box meshCentre +- meshExtent. All-zero (hidden)
// instances are skipped. Negative when no instance is drawn or positions is invalid.
LIBERA_RUNTIME_CORE_API auto cpuSpriteGpuReach(const float* instances, std::size_t count, const double meshCentre[3],
    const double meshExtent[3], const CpuSpriteGpuBox& positions) noexcept -> double;

// The reach of sprites with one quad each (no composition parts) whose Size output the CPU knows (program.sizeSource):
// half the largest drawn diagonal (the particle size times |sizeScale|, or the constant) times lengthScale (the
// largest axis scale from effect lengths to the instance's space; the engine passes a bound, so this never
// under-reaches). Negative when the program's size is not known or no particle is finite.
LIBERA_RUNTIME_CORE_API auto cpuSpriteGpuSizeReach(const draw::CpuSpriteGpuProgram& program, const RenderParticle* particles,
    std::size_t count, double sizeScale, double lengthScale) noexcept -> double;
// The same from the largest diagonal of the particle sizes (negative: none is finite; a constant size does not ask).
LIBERA_RUNTIME_CORE_API auto cpuSpriteGpuDiagonalReach(const draw::CpuSpriteGpuProgram& program, double diagonal, double sizeScale,
    double lengthScale) noexcept -> double;

// The reach added to the position box: the larger of the last two measured on the GPU, grown by 25 % (sizes change
// slowly, so a frame or two of lag stays inside it). Before a measurement (or where the GPU never draws, as in tests
// that render no frame) a CPU estimate (cpuSpriteGpuSizeReach), grown the same, stands in. Unknown without either;
// the engine then uses the scene-wide box.
class CpuSpriteGpuReachTracker final {
public:
    void estimate(double reach) noexcept { estimate_ = reach >= 0 ? reach : -1; }
    void add(double reach) noexcept
    {
        if (!(reach >= 0)) return;
        previous_ = latest_;
        latest_ = reach;
    }
    [[nodiscard]] auto known() const noexcept -> bool { return latest_ >= 0 || estimate_ >= 0; }
    [[nodiscard]] auto measured() const noexcept -> bool { return latest_ >= 0; }
    [[nodiscard]] auto margin() const noexcept -> double
    {
        return 1.25 * (latest_ >= 0 ? (previous_ > latest_ ? previous_ : latest_) : estimate_);
    }

private:
    double latest_ = -1;
    double previous_ = -1;
    double estimate_ = -1;
};

} // namespace liberafx
