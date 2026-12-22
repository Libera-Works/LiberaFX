// CPU Sprite Renderer instances (docs/design/sprite-materials.md): the part-major quad instances of a CPU sprite from
// its Render Graph outputs, already converted to host world. Shared by the CPU path (LiberaSpawnableRenderCpuSprites.cpp)
// and the CPU-on-GPU parity test (#151 fix 2b), which compares the GPU sprite chain against it.
#pragma once

#include "CoreMinimal.h"
#include "liberafx/engine/Renderer/LbParticleSprite.h"
#include "liberafx/engine/Renderer/LbRenderGraph.h"

struct LiberaParticleMaterialValues;

namespace LiberaCpuSpriteInstances
{
// Custom data floats after the colour: the system channels 4-19, then the particle index (channel 20).
constexpr int32 kLbExtraStride = 17;

struct FSlots
{
    int32 Stride = 0, Position = 0, Right = 0, Up = 0, Size = -1, Color = -1;
};

// Every particle's part 0, then part 1, ..., the particles of each part in order (the draw order, #168). The part's
// placement on the quad: offset in units of size, then scale and a rigid turn. materials (procedural sprites) give
// channel 19 (standard[3]); without them it is liberafx::cpuSpriteRandom01(id). False on a non-finite transform or an
// invalid animation time.
bool Build(const double* outputs, const FSlots& slots, const liberafx::RenderParticle* particles, int32 count,
    const uint32* order, const liberafx::ParticleSpriteAnimation* animation, bool frameBlend,
    const LiberaParticleMaterialValues* materials, TArray<FMatrix>& matrices, TArray<FLinearColor>& colors,
    TArray<float>& channels);
}
