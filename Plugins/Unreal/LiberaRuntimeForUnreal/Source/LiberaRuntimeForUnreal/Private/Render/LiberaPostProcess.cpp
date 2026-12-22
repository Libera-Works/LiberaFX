#include "Render/LiberaPostProcess.h"

#include "Components/LiberaSpawnableComponent.h"
#include "LiberaPostProcessViewExtension.h"
#include "Render/LiberaRenderTargets.h"
#include "Engine/World.h"
#include "SceneView.h"
#include "UObject/UObjectIterator.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"

namespace
{
using namespace liberafx::post_process;
}

void ApplyLiberaPostProcess(FPostProcessSettings& Settings, const float Block[16])
{
    Settings.AutoExposureBias += Block[Exposure];
    Settings.ColorSaturation.W *= 1.0f + Block[Saturation];
    Settings.ColorContrast.W *= 1.0f + Block[Contrast];
    Settings.SceneColorTint *= FLinearColor(1.0f + Block[TintR], 1.0f + Block[TintG], 1.0f + Block[TintB], 1.0f);
    Settings.VignetteIntensity = FMath::Max(Settings.VignetteIntensity, Block[Vignette]);
    // Unreal's fringe is in percent of the screen; the block is a fraction of the screen width.
    Settings.SceneFringeIntensity = FMath::Max(Settings.SceneFringeIntensity, Block[Aberration] * 100.0f);
    Settings.ColorOffset += FVector4(Block[FlashR], Block[FlashG], Block[FlashB], 0.0);
    Settings.BloomIntensity = FMath::Max(0.0f, Settings.BloomIntensity + Block[Bloom]);
}

bool ULiberaPostProcessSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    const auto* world = Outer ? Outer->GetWorld() : nullptr;
    return world && (world->WorldType == EWorldType::Game || world->WorldType == EWorldType::PIE ||
        world->WorldType == EWorldType::Editor);
}

void ULiberaPostProcessSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // #112 render targets: the view extension draws the world's slots before the composite reads the Distortion slot.
    auto* renderTargets = Collection.InitializeDependency<ULiberaRenderTargetSubsystem>();
    Extension = FSceneViewExtensions::NewExtension<FLiberaPostProcessViewExtension>(GetWorld(), this,
        renderTargets ? renderTargets->GetRegistry() : nullptr);
}

void ULiberaPostProcessSubsystem::Deinitialize()
{
    Extension.Reset();
    Super::Deinitialize();
}

bool ULiberaPostProcessSubsystem::MergeForCamera(const FVector& Location, const FRotator& Rotation, const FVector4d& Projection,
    float OutBlock[16]) const
{
    return Merge(Location, Rotation, Projection, nullptr, OutBlock);
}

bool ULiberaPostProcessSubsystem::MergeForView(const FSceneView& View, const FVector4d& Projection, float OutBlock[16]) const
{
    return Merge(View.ViewLocation, View.ViewRotation, Projection, &View, OutBlock);
}

bool ULiberaPostProcessSubsystem::Merge(const FVector& Location, const FRotator& Rotation, const FVector4d& Projection,
    const FSceneView* View, float OutBlock[16]) const
{
    const auto axes = FRotationMatrix(Rotation);
    const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
    const double camera[16]{right.X, up.X, forward.X, Location.X, right.Y, up.Y, forward.Y, Location.Y,
        right.Z, up.Z, forward.Z, Location.Z, 0, 0, 0, 1};
    const double projection[4]{Projection.X, Projection.Y, Projection.Z, Projection.W};
    TArray<Entry> entries;
    const auto* world = GetWorld();
    for (TObjectIterator<ULiberaSpawnableComponent> it; it; ++it)
        if (it->GetWorld() == world && it->IsRegistered() && (!View || it->DrawsRootRenderView(*View)))
            it->CollectPostProcess(camera, projection, entries);
    auto active = std::uint32_t{};
    const auto block = merge(entries.GetData(), static_cast<std::size_t>(entries.Num()), active);
    FMemory::Memcpy(OutBlock, block.data(), sizeof(float) * 16);
    return active != 0;
}
