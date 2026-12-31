#include "Render/LiberaPostProcessController.h"

#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "LiberaEditorServices.h"
#include "LiberaPostProcessMaterials.h"
#include "Render/LiberaPostProcess.h"

#include "liberafx/engine/Renderer/LbPostProcess.h"

static_assert(liberafx::post_process::kLbModules == 6, "a new module needs its value in the enum and its weight in the actor");

DEFINE_LOG_CATEGORY_STATIC(LogLiberaPostProcess, Log, All);

ALiberaPostProcessController::ALiberaPostProcessController()
{
    PrimaryActorTick.bCanEverTick = false;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root")); // so that the level editor can place and show it
}

float* ALiberaPostProcessController::Find(ELiberaPostProcessModule Module)
{
    switch (Module)
    {
    case ELiberaPostProcessModule::Distortion: return &DistortionWeight;
    case ELiberaPostProcessModule::RadialBlur: return &RadialBlurWeight;
    case ELiberaPostProcessModule::ChromaticAberration: return &ChromaticAberrationWeight;
    case ELiberaPostProcessModule::Negative: return &NegativeWeight;
    case ELiberaPostProcessModule::Vignette: return &VignetteWeight;
    case ELiberaPostProcessModule::Flash: return &FlashWeight;
    default: return nullptr;
    }
}

void ALiberaPostProcessController::SetModuleWeight(ELiberaPostProcessModule Module, float InWeight)
{
    if (auto* weight = Find(Module)) *weight = FMath::IsFinite(InWeight) ? FMath::Clamp(InWeight, 0.0f, 1.0f) : 0.0f;
}

float ALiberaPostProcessController::GetModuleWeight(ELiberaPostProcessModule Module) const
{
    const auto* weight = const_cast<ALiberaPostProcessController*>(this)->Find(Module);
    return weight ? *weight : 0.0f;
}

bool ALiberaPostProcessController::GetModuleValues(ELiberaPostProcessModule Module, TArray<float>& Values, int32 PlayerIndex) const
{
    Values.Reset();
    const auto* world = GetWorld();
    const auto* subsystem = world ? world->GetSubsystem<ULiberaPostProcessSubsystem>() : nullptr;
    return subsystem && subsystem->GetModuleValues(static_cast<int32>(Module), PlayerIndex, Values);
}

// The list is filled when the actor is made, not in the class: so a level names its materials, and they are cooked with it.
void ALiberaPostProcessController::PostActorCreated()
{
    Super::PostActorCreated();
    if (!Materials.IsEmpty() || HasAnyFlags(RF_ClassDefaultObject)) return;
    auto error = FString{};
    for (auto* material : LiberaPostProcessMaterials::Shipped(error)) Materials.Add(material);
    if (!error.IsEmpty()) UE_LOG(LogLiberaPostProcess, Warning, TEXT("LIBERA FX: %s"), *error);
}

void ALiberaPostProcessController::PostRegisterAllComponents()
{
    Super::PostRegisterAllComponents();
    auto* world = GetWorld();
    auto* subsystem = world ? world->GetSubsystem<ULiberaPostProcessSubsystem>() : nullptr;
    // Asks for their shaders now, so that they are there when an effect first needs them.
    if (auto* editor = ILiberaEditorServices::Get(); editor && world && !HasAnyFlags(RF_ClassDefaultObject))
        for (const auto& material : Materials)
            if (material) editor->IsScreenReady(*material, world->GetFeatureLevel());
    if (!subsystem || subsystem->AddController(this)) return;
    UE_LOG(LogLiberaPostProcess, Warning, TEXT("LIBERA FX: '%s' does nothing, because the world already has a LIBERA Post Process Controller. Remove one of them."), *GetName());
}

void ALiberaPostProcessController::PostUnregisterAllComponents()
{
    auto* world = GetWorld();
    if (auto* subsystem = world ? world->GetSubsystem<ULiberaPostProcessSubsystem>() : nullptr) subsystem->RemoveController(this);
    Super::PostUnregisterAllComponents();
}
