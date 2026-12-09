#include "Render/LiberaPostProcess.h"

#include "Components/LiberaSpawnableComponent.h"
#include "Engine/World.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "UObject/UObjectIterator.h"

#include "liberafx/LbPostProcess.h"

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

class FLiberaPostProcessViewExtension final : public FWorldSceneViewExtension
{
public:
    FLiberaPostProcessViewExtension(const FAutoRegister& AutoRegister, UWorld* InWorld, const ULiberaPostProcessSubsystem* InOwner)
        : FWorldSceneViewExtension(AutoRegister, InWorld), Owner(InOwner) {}

    void SetupViewFamily(FSceneViewFamily&) override {}
    void BeginRenderViewFamily(FSceneViewFamily&) override {}
    void SetupView(FSceneViewFamily&, FSceneView& View) override
    {
        const auto* owner = Owner.Get();
        const auto& projection = View.ViewMatrices.GetProjectionMatrix();
        if (!owner || !View.IsPerspectiveProjection() || projection.M[1][1] <= 0 || projection.M[0][0] <= 0) return;
        const auto fovY = 2.0 * FMath::Atan(1.0 / projection.M[1][1]);
        const auto aspect = projection.M[1][1] / projection.M[0][0];
        float block[16];
        if (owner->MergeForCamera(View.ViewLocation, View.ViewRotation, fovY, aspect, block))
            ApplyLiberaPostProcess(View.FinalPostProcessSettings, block);
    }

private:
    TWeakObjectPtr<const ULiberaPostProcessSubsystem> Owner;
};

bool ULiberaPostProcessSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    const auto* world = Outer ? Outer->GetWorld() : nullptr;
    return world && (world->WorldType == EWorldType::Game || world->WorldType == EWorldType::PIE ||
        world->WorldType == EWorldType::Editor);
}

void ULiberaPostProcessSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Extension = FSceneViewExtensions::NewExtension<FLiberaPostProcessViewExtension>(GetWorld(), this);
}

void ULiberaPostProcessSubsystem::Deinitialize()
{
    Extension.Reset();
    Super::Deinitialize();
}

bool ULiberaPostProcessSubsystem::MergeForCamera(const FVector& Location, const FRotator& Rotation, double FovY, double Aspect,
    float OutBlock[16]) const
{
    const auto axes = FRotationMatrix(Rotation);
    const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
    const double camera[16]{forward.X, right.X, up.X, Location.X, forward.Y, right.Y, up.Y, Location.Y,
        forward.Z, right.Z, up.Z, Location.Z, 0, 0, 0, 1};
    TArray<Entry> entries;
    const auto* world = GetWorld();
    for (TObjectIterator<ULiberaSpawnableComponent> it; it; ++it)
        if (it->GetWorld() == world && it->IsRegistered()) it->CollectPostProcess(camera, FovY, Aspect, entries);
    auto active = std::uint32_t{};
    const auto block = merge(entries.GetData(), static_cast<std::size_t>(entries.Num()), active);
    FMemory::Memcpy(OutBlock, block.data(), sizeof(float) * 16);
    return active != 0;
}
