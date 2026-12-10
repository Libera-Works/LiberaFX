// Render targets at runtime (docs/design/post-process.md §1.3, §2.1, #112): the project's slot definitions, the
// world's slot bindings (ULiberaRenderTargetSubsystem) and the draw registry the post-process view extension reads.
#include "Render/LiberaRenderTargets.h"

#include "LiberaRenderTargetRegistry.h"
#include "Dom/JsonObject.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TextureResource.h"

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRenderTargets, Log, All);

namespace
{
constexpr int32 MaximumSlots = 8;
const TCHAR* DistortionComposite = TEXT("builtin:distortion-composite");

bool ReadSlot(const TSharedPtr<FJsonObject>& object, FLiberaRenderTargetSlotDefinition& slot, FString& error)
{
    auto name = FString{};
    if (!object || !object->TryGetStringField(TEXT("name"), name) || name.Len() > 64 ||
        !FRegexMatcher(FRegexPattern(TEXT("^[A-Za-z][A-Za-z0-9_]*$")), name).FindNext())
    {
        error = TEXT("A render target slot name starts with a letter and has only letters, digits and '_' (at most 64).");
        return false;
    }
    slot.Name = FName(*name);
    const TArray<TSharedPtr<FJsonValue>>* channels = nullptr;
    if (!object->TryGetArrayField(TEXT("channels"), channels) || channels->Num() != 4)
    {
        error = FString::Printf(TEXT("Render target slot '%s' needs four channels (R, G, B, A)."), *name);
        return false;
    }
    slot.UsedChannels = 0;
    for (auto index = 0; index < 4; ++index)
    {
        const auto channel = (*channels)[index].IsValid() && (*channels)[index]->Type == EJson::Object ? (*channels)[index]->AsObject() : nullptr;
        auto label = FString{}, range = FString{};
        if (!channel || (channel->HasField(TEXT("range")) && (!channel->TryGetStringField(TEXT("range"), range) ||
                (range != TEXT("signed") && range != TEXT("unit")))))
        {
            error = FString::Printf(TEXT("Render target slot '%s': each channel is signed or unit."), *name);
            return false;
        }
        if (channel->TryGetStringField(TEXT("label"), label) && !label.IsEmpty()) slot.UsedChannels = index + 1;
    }
    if (!object->TryGetStringField(TEXT("blend"), slot.Blend) || LiberaRenderTargetBlendIndex(slot.Blend) < 0)
    {
        error = FString::Printf(TEXT("Render target slot '%s' blends Add, Max, Alpha or Multiply."), *name);
        return false;
    }
    slot.ClearMode = TEXT("EveryFrame");
    if (object->HasField(TEXT("clearMode")) && (!object->TryGetStringField(TEXT("clearMode"), slot.ClearMode) ||
        (slot.ClearMode != TEXT("EveryFrame") && slot.ClearMode != TEXT("InUse"))))
    {
        error = FString::Printf(TEXT("Render target slot '%s' clears EveryFrame or InUse."), *name);
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* clear = nullptr;
    double values[4]{};
    if (!object->TryGetArrayField(TEXT("clear"), clear) || clear->Num() != 4)
    {
        error = FString::Printf(TEXT("Render target slot '%s' needs a finite RGBA clear value."), *name);
        return false;
    }
    for (auto index = 0; index < 4; ++index)
    {
        if (!(*clear)[index].IsValid() || !(*clear)[index]->TryGetNumber(values[index]) || !FMath::IsFinite(values[index]) ||
            FMath::Abs(values[index]) > 65504)
        {
            error = FString::Printf(TEXT("Render target slot '%s' needs a finite RGBA clear value."), *name);
            return false;
        }
    }
    slot.Clear = FLinearColor(float(values[0]), float(values[1]), float(values[2]), float(values[3]));
    slot.bDepthTest = true;
    object->TryGetBoolField(TEXT("depthTest"), slot.bDepthTest);
    slot.Consumer.Reset();
    object->TryGetStringField(TEXT("consumer"), slot.Consumer);
    if (!slot.Consumer.IsEmpty() && slot.Consumer != DistortionComposite)
    {
        error = FString::Printf(TEXT("Render target slot '%s': unknown consumer '%s'. Known: %s."), *name, *slot.Consumer, DistortionComposite);
        return false;
    }
    return true;
}

TArray<FLiberaRenderTargetSlotDefinition> LoadSlots()
{
    auto path = FString{};
    if (const auto* settings = GetDefault<ULiberaRenderTargetSettings>(); settings && !settings->SlotDefinitions.FilePath.IsEmpty())
    {
        path = settings->SlotDefinitions.FilePath;
        if (FPaths::IsRelative(path)) path = FPaths::Combine(FPaths::ProjectDir(), path);
    }
    else if (const auto plugin = IPluginManager::Get().FindPlugin(TEXT("LiberaRuntimeForUnreal")))
    {
        path = FPaths::Combine(plugin->GetBaseDir(), TEXT("Resources"), TEXT("RenderTargets.json"));
    }
    auto json = FString{};
    auto slots = TArray<FLiberaRenderTargetSlotDefinition>{};
    auto error = FString{};
    if (path.IsEmpty() || !FFileHelper::LoadFileToString(json, *path))
    {
        UE_LOG(LogLiberaRenderTargets, Error, TEXT("Cannot read the render target slot definitions '%s'; no slot is defined."), *path);
        return slots;
    }
    if (!ParseLiberaRenderTargetSlots(json, slots, error))
    {
        UE_LOG(LogLiberaRenderTargets, Error, TEXT("Invalid render target slot definitions '%s': %s"), *path, *error);
        slots.Reset();
    }
    return slots;
}

EPixelFormat PixelFormat(ELiberaRenderTargetFormat format)
{
    switch (format)
    {
    case ELiberaRenderTargetFormat::RG16F: return PF_G16R16F;
    case ELiberaRenderTargetFormat::RGBA8: return PF_B8G8R8A8;
    default: return PF_FloatRGBA;
    }
}

ELiberaRenderTargetBlend Blend(const FString& blend)
{
    return ELiberaRenderTargetBlend(FMath::Max(LiberaRenderTargetBlendIndex(blend), int8(0)));
}
}

int8 LiberaRenderTargetBlendIndex(const FString& Blend)
{
    return Blend == TEXT("Add") ? int8(ELiberaRenderTargetBlend::Add) : Blend == TEXT("Max") ? int8(ELiberaRenderTargetBlend::Max)
        : Blend == TEXT("Alpha") ? int8(ELiberaRenderTargetBlend::Alpha) : Blend == TEXT("Multiply") ? int8(ELiberaRenderTargetBlend::Multiply)
        : int8(-1);
}

bool ParseLiberaRenderTargetSlots(const FString& Json, TArray<FLiberaRenderTargetSlotDefinition>& OutSlots, FString& OutError)
{
    OutSlots.Reset();
    auto root = TSharedPtr<FJsonValue>{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), root) || !root.IsValid())
    {
        OutError = TEXT("The slot list is not JSON.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* list = nullptr;
    if (root->Type == EJson::Object)
    {
        if (!root->AsObject()->TryGetArrayField(TEXT("defaultSlots"), list))
        {
            OutError = TEXT("A RenderTargets.json object needs \"defaultSlots\".");
            return false;
        }
    }
    else if (root->Type == EJson::Array)
    {
        list = &root->AsArray();
    }
    if (!list)
    {
        OutError = TEXT("A slot list is an array or a RenderTargets.json object.");
        return false;
    }
    if (list->Num() > MaximumSlots)
    {
        OutError = FString::Printf(TEXT("A project defines at most %d render target slots."), MaximumSlots);
        return false;
    }
    for (const auto& value : *list)
    {
        auto slot = FLiberaRenderTargetSlotDefinition{};
        if (!ReadSlot(value.IsValid() && value->Type == EJson::Object ? value->AsObject() : nullptr, slot, OutError))
        {
            OutSlots.Reset();
            return false;
        }
        // FName comparison ignores case, as the editor's rule.
        if (OutSlots.ContainsByPredicate([&](const auto& item) { return item.Name == slot.Name; }))
        {
            OutError = FString::Printf(TEXT("Render target slot '%s' is defined twice."), *slot.Name.ToString());
            OutSlots.Reset();
            return false;
        }
        OutSlots.Add(MoveTemp(slot));
    }
    return true;
}

const TArray<FLiberaRenderTargetSlotDefinition>& GetLiberaRenderTargetSlots()
{
    static const TArray<FLiberaRenderTargetSlotDefinition> slots = LoadSlots();
    return slots;
}

// Registry ---------------------------------------------------------------------------------------------------------

void FLiberaRenderTargetRegistry::SetSlots(TArray<FSlot> Slots)
{
    check(IsInGameThread());
    ENQUEUE_RENDER_COMMAND(LiberaRenderTargetSlots)([Self = AsShared(), Slots = MoveTemp(Slots)](FRHICommandListImmediate&) mutable
    {
        Self->RenderSlots = MoveTemp(Slots);
    });
}

void FLiberaRenderTargetRegistry::Submit(uint64 Key, TSharedPtr<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe> Sprites)
{
    check(IsInGameThread());
    if (Sprites)
    {
        GameThreadSlots.Add(Key, Sprites->Slot);
    }
    else
    {
        GameThreadSlots.Remove(Key);
    }
    ENQUEUE_RENDER_COMMAND(LiberaRenderTargetSprites)([Self = AsShared(), Key, Sprites](FRHICommandListImmediate&)
    {
        if (Sprites)
        {
            Self->RenderSprites.Add(Key, Sprites.ToSharedRef());
        }
        else
        {
            Self->RenderSprites.Remove(Key);
        }
    });
}

TSet<FName> FLiberaRenderTargetRegistry::GetSlotsInUse() const
{
    check(IsInGameThread());
    auto slots = TSet<FName>{};
    for (const auto& pair : GameThreadSlots) slots.Add(pair.Value);
    return slots;
}

FRDGTextureRef FLiberaRenderTargetRegistry::Render(FRDGBuilder& Graph, const FSceneView& View, const FPostProcessingInputs& Inputs,
    float& OutDistortionScale) const
{
    check(IsInRenderingThread());
    FRDGTextureRef distortion = nullptr;
    OutDistortionScale = 1.0f;
    for (const auto& slot : RenderSlots)
    {
        auto sprites = TArray<TSharedRef<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe>>{};
        for (const auto& pair : RenderSprites)
            if (pair.Value->Slot == slot.Pass.Slot) sprites.Add(pair.Value);
        auto rect = FIntRect{};
        const auto texture = AddLiberaRenderTargetSlotPasses(Graph, View, Inputs, slot.Pass, sprites, rect);
        if (slot.Texture)
            AddLiberaRenderTargetCopyPass(Graph, View, texture, rect, slot.Texture->GetRenderTargetTexture(), slot.Pass.Clear);
        if (texture && slot.bDistortion && !distortion)
        {
            distortion = texture;
            OutDistortionScale = FMath::Clamp(slot.Pass.Scale, 0.0625f, 1.0f);
        }
    }
    return distortion;
}

void FLiberaRenderTargetHandle::Submit(FLiberaRenderTargetSprites&& Sprites)
{
    Sprites.Slot = Slot;
    Sprites.Blend = Blend;
    Registry->Submit(Key, MakeShared<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe>(MoveTemp(Sprites)));
    bSubmitted = true;
}

void FLiberaRenderTargetHandle::Clear()
{
    if (!bSubmitted) return;
    Registry->Submit(Key, nullptr);
    bSubmitted = false;
}

// Subsystem --------------------------------------------------------------------------------------------------------

bool ULiberaRenderTargetSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    const auto* world = Outer ? Outer->GetWorld() : nullptr;
    return world && (world->WorldType == EWorldType::Game || world->WorldType == EWorldType::PIE ||
        world->WorldType == EWorldType::Editor);
}

void ULiberaRenderTargetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Registry = MakeShared<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe>();
    if (GetDefault<ULiberaRenderTargetSettings>()->bAutoCreateDefaultSlots)
    {
        for (const auto& slot : GetLiberaRenderTargetSlots())
        {
            auto binding = FBinding{};
            binding.Format = slot.UsedChannels <= 2 ? ELiberaRenderTargetFormat::RG16F : ELiberaRenderTargetFormat::RGBA16F;
            Bindings.Add(slot.Name, MoveTemp(binding));
        }
    }
    PublishBindings();
}

void ULiberaRenderTargetSubsystem::Deinitialize()
{
    Bindings.Reset();
    if (Registry) PublishBindings();
    // Render commands keep the registry alive until they ran; the view extension holds its own reference.
    Registry.Reset();
    Super::Deinitialize();
}

ULiberaRenderTargetSubsystem* ULiberaRenderTargetSubsystem::Find(const UWorld* World)
{
    return World ? World->GetSubsystem<ULiberaRenderTargetSubsystem>() : nullptr;
}

bool ULiberaRenderTargetSubsystem::RegisterRenderTargetFormat(FName Slot, ELiberaRenderTargetFormat Format, float ResolutionScale)
{
    if (!GetLiberaRenderTargetSlots().ContainsByPredicate([&](const auto& item) { return item.Name == Slot; }) ||
        !FMath::IsFinite(ResolutionScale) || ResolutionScale <= 0)
        return false;
    auto& binding = Bindings.FindOrAdd(Slot);
    binding.Format = Format;
    binding.Scale = FMath::Clamp(ResolutionScale, 0.0625f, 1.0f);
    binding.Texture.Reset();
    PublishBindings();
    return true;
}

bool ULiberaRenderTargetSubsystem::RegisterRenderTarget(FName Slot, UTextureRenderTarget2D* Texture)
{
    if (!Texture || !GetLiberaRenderTargetSlots().ContainsByPredicate([&](const auto& item) { return item.Name == Slot; }))
        return false;
    if (!Texture->GetResource()) Texture->UpdateResourceImmediate(false);
    auto& binding = Bindings.FindOrAdd(Slot);
    binding.Scale = 1.0f;
    binding.Texture.Reset(Texture);
    PublishBindings();
    return true;
}

void ULiberaRenderTargetSubsystem::UnregisterRenderTarget(FName Slot)
{
    if (Bindings.Remove(Slot) > 0) PublishBindings();
}

bool ULiberaRenderTargetSubsystem::IsRenderTargetBound(FName Slot) const
{
    return Bindings.Contains(Slot);
}

TArray<FName> ULiberaRenderTargetSubsystem::GetSlotNames() const
{
    auto names = TArray<FName>{};
    for (const auto& slot : GetLiberaRenderTargetSlots()) names.Add(slot.Name);
    return names;
}

TArray<FName> ULiberaRenderTargetSubsystem::GetUnboundSlotsInUse() const
{
    auto names = TArray<FName>{};
    if (!Registry) return names;
    for (const auto& slot : Registry->GetSlotsInUse())
        if (!Bindings.Contains(slot)) names.Add(slot);
    return names;
}

void ULiberaRenderTargetSubsystem::PublishBindings()
{
    auto slots = TArray<FLiberaRenderTargetRegistry::FSlot>{};
    for (const auto& definition : GetLiberaRenderTargetSlots())
    {
        const auto* binding = Bindings.Find(definition.Name);
        if (!binding) continue;
        auto& slot = slots.AddDefaulted_GetRef();
        slot.Pass.Slot = definition.Name;
        slot.Pass.Blend = Blend(definition.Blend);
        slot.Pass.Clear = definition.Clear;
        slot.Pass.bDepthTest = definition.bDepthTest;
        slot.Pass.Format = PixelFormat(binding->Format);
        slot.Pass.Scale = binding->Scale;
        slot.bDistortion = definition.Consumer == DistortionComposite;
        if (auto* texture = binding->Texture.Get())
        {
            slot.Pass.Format = texture->GetFormat();
            slot.Texture = texture->GameThread_GetRenderTargetResource();
        }
    }
    Registry->SetSlots(MoveTemp(slots));
}
