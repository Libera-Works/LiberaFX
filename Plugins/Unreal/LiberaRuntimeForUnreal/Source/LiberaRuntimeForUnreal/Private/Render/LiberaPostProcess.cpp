#include "Render/LiberaPostProcess.h"

#include "Components/LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaPostProcessViewExtension.h"
#include "Render/LiberaPostProcessController.h"
#include "Render/LiberaRenderTargets.h"
#include "Engine/World.h"
#include "SceneView.h"
#include "UObject/UObjectIterator.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"
#include "liberafx/engine/Renderer/LbRadialBlur.h"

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

bool ULiberaPostProcessSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    const auto* world = Outer ? Outer->GetWorld() : nullptr;
    return world && (world->WorldType == EWorldType::Game || world->WorldType == EWorldType::PIE ||
        world->WorldType == EWorldType::Editor || world->WorldType == EWorldType::EditorPreview);
}

void ULiberaPostProcessSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    // #112 render targets: the view extension draws the world's slots before the materials read the buffer Distortion.
    auto* renderTargets = Collection.InitializeDependency<ULiberaRenderTargetSubsystem>();
    Extension = FSceneViewExtensions::NewExtension<FLiberaPostProcessViewExtension>(GetWorld(), this,
        renderTargets ? renderTargets->GetRegistry() : nullptr);
}

void ULiberaPostProcessSubsystem::Deinitialize()
{
    Extension.Reset();
    Super::Deinitialize();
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
    TArrayView<ModuleEntry> Out, TArray<FVector4f>& OutBlur, float& OutBlurOpacity) const
{
    const auto camera = CameraToWorld(View.ViewLocation, View.ViewRotation);
    const double projection[4]{Projection.X, Projection.Y, Projection.Z, Projection.W};
    auto entries = TArray<ModuleEntry>{};
    auto places = std::vector<RadialBlurPoint>{};
    for (TObjectIterator<ULiberaEffectComponent> it; it; ++it)
        if (const auto* play = it->FindPlay(); play && it->GetWorld() == GetWorld() && it->IsRegistered() && play->DrawsRootRenderView(View))
        {
            play->CollectPostProcessModules(camera.GetData(), projection, entries);
            play->CollectRadialBlur(camera.GetData(), projection, places);
        }
    float weights[kLbModules];
    for (auto index = 0u; index < kLbModules; ++index)
        weights[index] = FMath::Clamp(Controller.Weight, 0.0f, 1.0f) * Controller.GetModuleWeight(static_cast<ELiberaPostProcessModule>(index + 1));
    ModuleEntry merged[kLbModules]{};
    const auto count = mergeModules(entries.GetData(), static_cast<std::size_t>(entries.Num()), weights, kLbModules, merged);
    for (auto index = std::size_t{}; index < count; ++index) Out[static_cast<int32>(merged[index].module) - 1] = merged[index];
    // #556: the places of the radial blur; the module's own values are their sum, for a material of the game that knows one centre.
    auto& blur = Out[static_cast<int32>(Module::RadialBlur) - 1];
    blur = {};
    const auto all = mergeRadialBlur(places, weights[static_cast<int32>(Module::RadialBlur) - 1]);
    if (!places.empty())
    {
        blur.module = Module::RadialBlur;
        blur.values = {all.strength, all.u, all.v};
        OutBlurOpacity = all.opacity;
        for (const auto& place : places)
        {
            const auto row = radialBlurRow(place);
            for (auto lane = 0; lane < 12; lane += 4) OutBlur.Emplace(row[lane], row[lane + 1], row[lane + 2], row[lane + 3]);
        }
    }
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
    const auto say = [this](const FString& who)
    {
        bToldMissingController = true;
        UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: %s changes the screen, but the world has no Controller for it, so nothing is seen of that. ")
            TEXT("Place the actor LIBERA Post Process Controller in the level. This is said once for each world."), *who);
    };
    const auto* targets = GetWorld()->GetSubsystem<ULiberaRenderTargetSubsystem>();
    if (targets && targets->DrawsDistortion()) return say(TEXT("an effect that draws into the render target Distortion"));
    auto entries = TArray<ModuleEntry>{};
    auto places = std::vector<RadialBlurPoint>{};
    for (TObjectIterator<ULiberaEffectComponent> it; it; ++it)
    {
        const auto* play = it->FindPlay();
        if (!play || it->GetWorld() != GetWorld() || !it->IsRegistered()) continue;
        play->CollectRadialBlur(camera.GetData(), projection, places); // #556: its renderer cards give no module values
        if (!play->CollectPostProcessModules(camera.GetData(), projection, entries) && places.empty()) continue;
        return say(FString::Printf(TEXT("the effect of '%s'"), *GetNameSafe(it->GetOwner())));
    }
}

double ULiberaPostProcessSubsystem::GetNewestRenderedTime(double PreviousTime, double Tolerance) const
{
    return Extension ? Extension->GetRenderedFrames().Newest(PreviousTime, Tolerance) : PreviousTime;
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
