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
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "SceneView.h"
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
        // #216: the editor's project.lfxsettings carries "renderTargetSlots"; RenderTargets.json "defaultSlots".
        if (!root->AsObject()->TryGetArrayField(TEXT("renderTargetSlots"), list) &&
            !root->AsObject()->TryGetArrayField(TEXT("defaultSlots"), list))
        {
            OutError = TEXT("A slot list object needs \"defaultSlots\" (RenderTargets.json) or \"renderTargetSlots\" (project.lfxsettings).");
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

namespace
{
TArray<FLiberaRenderTargetSlotDefinition>& SlotList()
{
    static TArray<FLiberaRenderTargetSlotDefinition> slots = LoadSlots();
    return slots;
}
}

const TArray<FLiberaRenderTargetSlotDefinition>& GetLiberaRenderTargetSlots()
{
    return SlotList();
}

void SetLiberaRenderTargetSlots(TArray<FLiberaRenderTargetSlotDefinition> Slots)
{
    check(IsInGameThread());
    SlotList() = MoveTemp(Slots);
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
        if (!Sprites)
        {
            Self->RenderEntries.Remove(Key);
            return;
        }
        auto& entry = Self->RenderEntries.FindOrAdd(Key);
        entry.Slot = Sprites->Slot;
        entry.Blend = Sprites->Blend;
        entry.Order = Sprites->Order;
        entry.Sprites = Sprites;
        entry.Meshes = nullptr;
    });
}

void FLiberaRenderTargetRegistry::SubmitMeshes(uint64 Key, FName Slot, int8 Blend, int32 Order, FLiberaRenderTargetMeshSource Source)
{
    check(IsInGameThread());
    GameThreadSlots.Add(Key, Slot);
    ENQUEUE_RENDER_COMMAND(LiberaRenderTargetMeshes)([Self = AsShared(), Key, Slot, Blend, Order, Source = MoveTemp(Source)](
        FRHICommandListImmediate&) mutable
    {
        auto& entry = Self->RenderEntries.FindOrAdd(Key);
        entry.Slot = Slot;
        entry.Blend = Blend;
        entry.Order = Order;
        entry.Sprites.Reset();
        entry.Meshes = MoveTemp(Source);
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
    float& OutDistortionScale)
{
    check(IsInRenderingThread());
    FRDGTextureRef distortion = nullptr;
    OutDistortionScale = 1.0f;
    // In Use textures of views that stopped rendering are released after a while.
    const auto frame = uint64(GFrameCounterRenderThread);
    for (auto it = Kept.CreateIterator(); it; ++it)
        if (it->Value.Frame + 120 < frame) it.RemoveCurrent();
    const auto viewKey = View.GetViewKey();
    for (const auto& slot : RenderSlots)
    {
        // The slot's entries in target.order (#130), ties in submission order (keys grow with each new renderer).
        auto entries = TArray<TPair<uint64, const FEntry*>>{};
        for (const auto& pair : RenderEntries)
            if (pair.Value.Slot == slot.Pass.Slot) entries.Emplace(pair.Key, &pair.Value);
        entries.Sort([](const TPair<uint64, const FEntry*>& a, const TPair<uint64, const FEntry*>& b)
        {
            return a.Value->Order != b.Value->Order ? a.Value->Order < b.Value->Order : a.Key < b.Key;
        });
        // Mesh entries gather this view's batches into storage that outlives the pass setup (draws point into it).
        auto meshes = TArray<FLiberaRenderTargetMeshes>{};
        meshes.Reserve(entries.Num());
        auto draws = TArray<FLiberaRenderTargetDraw>{};
        for (const auto& pair : entries)
        {
            const auto* entry = pair.Value;
            auto draw = FLiberaRenderTargetDraw{};
            draw.Blend = entry->Blend;
            if (entry->Sprites)
            {
                draw.Sprites = entry->Sprites.Get();
                draws.Add(draw);
                continue;
            }
            auto& item = meshes.AddDefaulted_GetRef();
            if (entry->Meshes) entry->Meshes(View, item);
            if (!item.Proxy || (!item.bStaticMeshes && item.Batches.IsEmpty())) continue;
            draw.Meshes = &item;
            draws.Add(draw);
        }
        // #132 In Use: a view's texture survives while anything draws into the slot; with nothing to draw it is
        // dropped, so the consumer stops and the next draw starts from the clear value.
        const auto keepKey = TPair<FName, uint32>(slot.Pass.Slot, viewKey);
        const auto keeps = slot.bInUse && viewKey != 0;
        FRDGTextureRef kept = nullptr;
        if (keeps && draws.IsEmpty())
        {
            Kept.Remove(keepKey);
        }
        else if (const auto* stored = keeps ? Kept.Find(keepKey) : nullptr; stored && stored->Texture)
        {
            kept = Graph.RegisterExternalTexture(stored->Texture, TEXT("Libera.RenderTarget.Kept"));
        }
        auto rect = FIntRect{};
        const auto texture = AddLiberaRenderTargetSlotPasses(Graph, View, Inputs, slot.Pass, draws, kept, rect);
        if (keeps && texture)
        {
            auto& stored = Kept.FindOrAdd(keepKey);
            stored.Texture = Graph.ConvertToExternalTexture(texture);
            stored.Frame = frame;
        }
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
    Sprites.Order = Order;
    Registry->Submit(Key, MakeShared<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe>(MoveTemp(Sprites)));
    bSubmitted = true;
}

void FLiberaRenderTargetHandle::SubmitMeshes(FLiberaRenderTargetMeshSource&& Source)
{
    Registry->SubmitMeshes(Key, Slot, Blend, Order, MoveTemp(Source));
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

bool ULiberaRenderTargetSubsystem::DrawsDistortion() const
{
    if (!Registry) return false;
    const auto used = Registry->GetSlotsInUse();
    for (const auto& slot : GetLiberaRenderTargetSlots())
        if (slot.Consumer == DistortionComposite && used.Contains(slot.Name) && Bindings.Contains(slot.Name)) return true;
    return false;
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
        slot.bInUse = definition.ClearMode == TEXT("InUse");
        if (auto* texture = binding->Texture.Get())
        {
            slot.Pass.Format = texture->GetFormat();
            slot.Texture = texture->GameThread_GetRenderTargetResource();
        }
    }
    Registry->SetSlots(MoveTemp(slots));
}
