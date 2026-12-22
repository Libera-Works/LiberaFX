#include "LiberaCpuSpriteInstances.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/LiberaFX.h"

bool LiberaCpuSpriteInstances::Build(const double* outputs, const FSlots& slots, const liberafx::RenderParticle* particles,
    int32 count, const uint32* order, const liberafx::ParticleSpriteAnimation* animation, bool frameBlend,
    const LiberaParticleMaterialValues* materials, TArray<FMatrix>& matrices, TArray<FLinearColor>& colors,
    TArray<float>& channels)
{
    const auto parts = animation ? static_cast<int32>(animation->partCount()) : 1;
    matrices.Reset(count * parts);
    colors.Reset(count * parts);
    channels.Reset(count * parts * kLbExtraStride);
    for (auto part = 0; part < parts; ++part)
    {
        for (auto rank = 0; rank < count; ++rank)
        {
            const auto index = static_cast<int32>(order[rank]);
            const auto& particle = particles[index];
            const auto* row = outputs + index * slots.Stride;
            auto center = FVector(row[slots.Position], row[slots.Position + 1], row[slots.Position + 2]);
            auto axisX = FVector(row[slots.Right], row[slots.Right + 1], row[slots.Right + 2]);
            auto axisY = FVector(row[slots.Up], row[slots.Up + 1], row[slots.Up + 2]);
            auto width = slots.Size >= 0 ? row[slots.Size] : 1.0, height = slots.Size >= 0 ? row[slots.Size + 1] : 1.0;
            auto sprite = liberafx::ParticleSpriteSample{};
            sprite.uv[2] = sprite.uv[3] = sprite.nextUv[2] = sprite.nextUv[3] = 1;
            sprite.scaleX = sprite.scaleY = 1;
            sprite.frameCount = 1;
            if (animation && animation->sample(static_cast<std::size_t>(part), particle.age, sprite, frameBlend) != liberafx::Result::Ok)
                return false;
            // The part's placement on the quad: offset in units of size, then scale and turn.
            center += axisX * (width * sprite.x) + axisY * (height * sprite.y);
            width *= sprite.scaleX;
            height *= sprite.scaleY;
            const auto cosine = FMath::Cos(sprite.rotation), sine = FMath::Sin(sprite.rotation);
            const auto turnedX = axisX * cosine + axisY * sine;
            axisY = axisY * cosine - axisX * sine;
            axisX = turnedX;
            auto normal = FVector::CrossProduct(axisX, axisY).GetSafeNormal();
            if (normal.IsNearlyZero()) normal = FVector::UpVector;
            const auto matrix = FMatrix(axisX * width, axisY * height, normal, center);
            if (matrix.ContainsNaN()) return false;
            matrices.Add(matrix);
            colors.Add(slots.Color >= 0 ? FLinearColor(row[slots.Color], row[slots.Color + 1], row[slots.Color + 2], row[slots.Color + 3])
                : FLinearColor::White);
            const auto random = materials ? materials[index].standard[3] : liberafx::cpuSpriteRandom01(particle.id);
            const float values[kLbExtraStride]{
                static_cast<float>(sprite.uv[0]), static_cast<float>(sprite.uv[1]), static_cast<float>(sprite.uv[2]), static_cast<float>(sprite.uv[3]),
                static_cast<float>(sprite.nextUv[0]), static_cast<float>(sprite.nextUv[1]), static_cast<float>(sprite.nextUv[2]), static_cast<float>(sprite.nextUv[3]),
                static_cast<float>(sprite.blend), static_cast<float>(sprite.framePosition), static_cast<float>(sprite.frameCount), static_cast<float>(sprite.phase),
                static_cast<float>(particle.age), particle.life > 0 ? static_cast<float>(FMath::Clamp(particle.age / particle.life, 0.0, 1.0)) : 0.0f,
                static_cast<float>(particle.life), static_cast<float>(random), static_cast<float>(index)};
            channels.Append(values, kLbExtraStride);
        }
    }
    return true;
}
