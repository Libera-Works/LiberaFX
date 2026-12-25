#include "Render/LiberaPostProcess.h"

#include "Components/LiberaSpawnableComponent.h"
#include "LiberaPostProcessViewExtension.h"
#include "Render/LiberaPostProcessController.h"
#include "Render/LiberaRenderTargets.h"
#include "Engine/World.h"
#include "SceneView.h"
#include "UObject/UObjectIterator.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"

namespace
{
using namespace liberafx::post_process;

TStaticArray<double, 16> CameraToWorld(const FVector& location, const FRotator& rotation)
{
    const auto axes = FRotationMatrix(rotation);
    const auto forward = axes.GetUnitAxis(EAxis::X), right = axes.GetUnitAxis(EAxis::Y), up = axes.GetUnitAxis(EAxis::Z);
    return {right.X, up.X, forward.X, location.X, right.Y, up.Y, forward.Y, location.Y, right.Z, up.Z, forward.Z, location.Z, 0, 0, 0, 1};
}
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
    const auto camera = CameraToWorld(Location, Rotation);
    const double projection[4]{Projection.X, Projection.Y, Projection.Z, Projection.W};
    TArray<Entry> entries;
    const auto* world = GetWorld();
    for (TObjectIterator<ULiberaSpawnableComponent> it; it; ++it)
        if (it->GetWorld() == world && it->IsRegistered() && (!View || it->DrawsRootRenderView(*View)))
            it->CollectPostProcess(camera.GetData(), projection, entries);
    auto active = std::uint32_t{};
    const auto block = merge(entries.GetData(), static_cast<std::size_t>(entries.Num()), active);
    FMemory::Memcpy(OutBlock, block.data(), sizeof(float) * 16);
    return active != 0;
}

bool ULiberaPostProcessSubsystem::AddController(ALiberaPostProcessController* Controller)
{
    Controllers.RemoveAll([](const auto& item) { return !item.IsValid(); });
    Controllers.AddUnique(Controller);
    const auto* working = GetController();
    return !working || working == Controller || !Controller->bPostProcessEnabled;
}

void ULiberaPostProcessSubsystem::RemoveController(ALiberaPostProcessController* Controller)
{
    Controllers.Remove(Controller);
}

const ALiberaPostProcessController* ULiberaPostProcessSubsystem::GetController() const
{
    for (const auto& item : Controllers)
        if (const auto* controller = item.Get(); controller && controller->bPostProcessEnabled) return controller;
    return nullptr;
}

void ULiberaPostProcessSubsystem::MergeModules(const FSceneView& View, const FVector4d& Projection, const ALiberaPostProcessController& Controller,
    TArrayView<ModuleEntry> Out) const
{
    const auto camera = CameraToWorld(View.ViewLocation, View.ViewRotation);
    const double projection[4]{Projection.X, Projection.Y, Projection.Z, Projection.W};
    auto entries = TArray<ModuleEntry>{};
    for (TObjectIterator<ULiberaSpawnableComponent> it; it; ++it)
        if (it->GetWorld() == GetWorld() && it->IsRegistered() && it->DrawsRootRenderView(View))
            it->CollectPostProcessModules(camera.GetData(), projection, entries);
    float weights[kLbModules];
    for (auto index = 0u; index < kLbModules; ++index)
        weights[index] = FMath::Clamp(Controller.Weight, 0.0f, 1.0f) * Controller.GetModuleWeight(static_cast<ELiberaPostProcessModule>(index + 1));
    ModuleEntry merged[kLbModules]{};
    const auto count = mergeModules(entries.GetData(), static_cast<std::size_t>(entries.Num()), weights, kLbModules, merged);
    for (auto index = std::size_t{}; index < count; ++index) Out[static_cast<int32>(merged[index].module) - 1] = merged[index];
    // Distortion is asked for by drawing into its buffer; the weight is its strength.
    const auto* targets = GetWorld()->GetSubsystem<ULiberaRenderTargetSubsystem>();
    const auto strength = weights[static_cast<int32>(Module::Distortion) - 1];
    if (strength <= 0 || !targets || !targets->DrawsDistortion()) return;
    auto& distortion = Out[static_cast<int32>(Module::Distortion) - 1];
    distortion.module = Module::Distortion;
    distortion.values[0] = strength;
}

void ULiberaPostProcessSubsystem::ReportMissingController(const FSceneView& View, const FVector4d& Projection) const
{
    if (bToldMissingController) return;
    const auto camera = CameraToWorld(View.ViewLocation, View.ViewRotation);
    const double projection[4]{Projection.X, Projection.Y, Projection.Z, Projection.W};
    auto entries = TArray<ModuleEntry>{};
    for (TObjectIterator<ULiberaSpawnableComponent> it; it; ++it)
    {
        if (it->GetWorld() != GetWorld() || !it->IsRegistered() || !it->CollectPostProcessModules(camera.GetData(), projection, entries)) continue;
        bToldMissingController = true;
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: the effect of '%s' changes the screen, but the world has no Controller for it, so nothing is seen of that. ")
            TEXT("Place the actor LIBERA Post Process Controller in the level. This is said once for each world."), *GetNameSafe(it->GetOwner()));
        return;
    }
}

bool ULiberaPostProcessSubsystem::GetModuleValues(int32 InModule, int32 PlayerIndex, TArray<float>& Values) const
{
    const auto* all = Extension ? Extension->GetScreen().Find(PlayerIndex) : nullptr;
    if (!all || InModule < 1 || InModule > static_cast<int32>(kLbModules)) return false;
    const auto& entry = (*all)[InModule - 1];
    if (static_cast<int32>(entry.module) != InModule) return false;
    auto count = entry.module == Module::Distortion ? 1 : 0;
    for (const auto& property : kLbModulePropertyTable)
        if (property.module == entry.module) count = FMath::Max(count, property.first + property.count);
    Values.Append(entry.values.data(), count);
    return true;
}
