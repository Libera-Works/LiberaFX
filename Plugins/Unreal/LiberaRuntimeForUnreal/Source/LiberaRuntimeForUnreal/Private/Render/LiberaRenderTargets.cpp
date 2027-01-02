// Render targets at runtime (docs/design/post-process.md §1.3, §2.1, #112): the project's slot definitions, the
// world's slot bindings (ULiberaRenderTargetSubsystem) and the draw registry the post-process view extension reads.
#include "Render/LiberaRenderTargets.h"

#include "LiberaProjectAsset.h"
#include "LiberaRenderTargetRegistry.h"
#include "Render/LiberaRenderViewTokens.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"

#include "liberafx/engine/Renderer/LbTargetSlotBlock.h"
#include <string>
#include <string_view>

static_assert(uint8(ELiberaRenderTargetFormat::RG16F) == uint8(liberafx::draw::SlotFormat::RG16F) &&
    uint8(ELiberaRenderTargetFormat::RGBA8) == uint8(liberafx::draw::SlotFormat::RGBA8), "Core's formats of a slot");

DEFINE_LOG_CATEGORY_STATIC(LogLiberaRenderTargets, Log, All);

namespace
{
const TCHAR* Distortion = TEXT("Distortion"); // the slot that the module Distortion reads (#526)

TArray<FLiberaRenderTargetSlotDefinition> LoadSlots()
{
    const auto& setting = GetDefault<ULiberaRenderTargetSettings>()->ProjectAsset;
    auto slots = TArray<FLiberaRenderTargetSlotDefinition>{};
    auto error = FString{};
    auto block = TConstArrayView<uint8>{}; // no asset: the default slots
    if (!setting.IsNull())
    {
        const auto* asset = setting.LoadSynchronous();
        if (asset) block = asset->GetRenderTargetSlots();
        if (block.IsEmpty())
        {
            UE_LOG(LogLiberaRenderTargets, Error, TEXT("%s '%s' (Project Settings > Plugins > Libera Render Targets > Project Asset), so the default "
                "slot is used. Import the LIBERA editor's project.lfxsettings and choose the asset there."),
                asset ? TEXT("There are no render target slots in") : TEXT("There is no asset"), *setting.ToString());
        }
    }
    if (ReadLiberaRenderTargetSlots(block, slots, error)) return slots;
    UE_LOG(LogLiberaRenderTargets, Error, TEXT("The render target slots of '%s' cannot be used, so the default slot is used: %s Reimport the asset."),
        *setting.ToString(), *error);
    ReadLiberaRenderTargetSlots({}, slots, error);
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
    const auto utf8 = FTCHARToUTF8(*Blend);
    return int8(int32(liberafx::draw::slotBlend(std::string_view(utf8.Get(), utf8.Length()))) - 1);
}

bool ReadLiberaRenderTargetSlots(TConstArrayView<uint8> Block, TArray<FLiberaRenderTargetSlotDefinition>& OutSlots, FString& OutError)
{
    OutSlots.Reset();
    auto block = liberafx::draw::TargetSlotBlock{};
    auto error = std::string{};
    if (!block.load(Block.GetData(), Block.Num(), error))
    {
        OutError = UTF8_TO_TCHAR(error.c_str());
        return false;
    }
    const TCHAR* const blends[] = {TEXT("Add"), TEXT("Max"), TEXT("Alpha"), TEXT("Multiply")};
    for (auto index = std::size_t{}; index < block.slots().size(); ++index)
    {
        const auto slot = liberafx::draw::targetSlotOf(block.slots(), index);
        auto& out = OutSlots.AddDefaulted_GetRef();
        out.Name = FName(UTF8_TO_TCHAR(slot.name.c_str()));
        out.Blend = blends[int32(slot.blend) - 1];
        out.Clear = FLinearColor(slot.clear[0], slot.clear[1], slot.clear[2], slot.clear[3]);
        out.ClearMode = slot.inUse ? TEXT("InUse") : TEXT("EveryFrame");
        out.bDepthTest = slot.depthTest;
        out.UsedChannels = slot.usedChannels;
        out.Format = ELiberaRenderTargetFormat(slot.format);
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
    for (TObjectIterator<ULiberaRenderTargetSubsystem> it; it; ++it)
        if (it->GetRegistry()) it->UseSlots();
}

#if WITH_EDITOR
void ReloadLiberaRenderTargetSlots()
{
    SetLiberaRenderTargetSlots(LoadSlots());
}

void ULiberaRenderTargetSettings::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
    Super::PostEditChangeProperty(Event);
    if (Event.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ULiberaRenderTargetSettings, ProjectAsset)) ReloadLiberaRenderTargetSlots();
}
#endif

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
        entry.View = Sprites->View;
        entry.Sprites = Sprites;
        entry.Meshes = nullptr;
    });
}

void FLiberaRenderTargetRegistry::SubmitMeshes(uint64 Key, FName Slot, int8 Blend, int32 Order, FPrimitiveComponentId View,
    FLiberaRenderTargetMeshSource Source)
{
    check(IsInGameThread());
    GameThreadSlots.Add(Key, Slot);
    ENQUEUE_RENDER_COMMAND(LiberaRenderTargetMeshes)([Self = AsShared(), Key, Slot, Blend, Order, View, Source = MoveTemp(Source)](
        FRHICommandListImmediate&) mutable
    {
        auto& entry = Self->RenderEntries.FindOrAdd(Key);
        entry.Slot = Slot;
        entry.Blend = Blend;
        entry.Order = Order;
        entry.View = View;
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
            if (pair.Value.Slot == slot.Pass.Slot && LiberaRenderViews::Draws(View, pair.Value.View)) entries.Emplace(pair.Key, &pair.Value);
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
        // dropped, and the next draw starts from the clear value.
        const auto keepKey = TPair<FName, uint32>(slot.Pass.Slot, viewKey);
        const auto keeps = slot.bInUse && viewKey != 0;
        FRDGTextureRef kept = nullptr;
        if (keeps && draws.IsEmpty())
        {
            Kept.Remove(keepKey);
        }
        else if (const auto* stored = keeps ? Kept.Find(keepKey) : nullptr; stored && stored->Texture && stored->Scale == slot.Pass.Scale)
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
            stored.Scale = slot.Pass.Scale;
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
    Sprites.View = View;
    Registry->Submit(Key, MakeShared<const FLiberaRenderTargetSprites, ESPMode::ThreadSafe>(MoveTemp(Sprites)));
    bSubmitted = true;
}

void FLiberaRenderTargetHandle::SubmitMeshes(FLiberaRenderTargetMeshSource&& Source)
{
    Registry->SubmitMeshes(Key, Slot, Blend, Order, View, MoveTemp(Source));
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
        world->WorldType == EWorldType::Editor || world->WorldType == EWorldType::EditorPreview);
}

void ULiberaRenderTargetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    Registry = MakeShared<FLiberaRenderTargetRegistry, ESPMode::ThreadSafe>();
    UseSlots();
}

void ULiberaRenderTargetSubsystem::UseSlots()
{
    const auto creates = GetDefault<ULiberaRenderTargetSettings>()->bAutoCreateDefaultSlots;
    auto names = TSet<FName>{};
    for (const auto& slot : GetLiberaRenderTargetSlots())
    {
        names.Add(slot.Name);
        auto* binding = Bindings.Find(slot.Name);
        if (!binding && creates && !Known.Contains(slot.Name))
        {
            binding = &Bindings.Add(slot.Name);
            binding->bAutomatic = true;
        }
        if (binding && binding->bAutomatic) binding->Format = slot.Format;
    }
    for (auto it = Bindings.CreateIterator(); it; ++it)
        if (!names.Contains(it->Key)) it.RemoveCurrent();
    Known = MoveTemp(names);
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
    const auto scale = liberafx::draw::targetSlotScale(ResolutionScale);
    if (scale == 0 || !GetLiberaRenderTargetSlots().ContainsByPredicate([&](const auto& item) { return item.Name == Slot; })) return false;
    auto& binding = Bindings.FindOrAdd(Slot);
    binding.Format = Format;
    binding.Scale = scale;
    binding.Texture.Reset();
    binding.bAutomatic = false;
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
    binding.bAutomatic = false;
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
        if (slot.Name == Distortion && used.Contains(slot.Name) && Bindings.Contains(slot.Name)) return true;
    return false;
}

bool ULiberaRenderTargetSubsystem::KeepsFront() const
{
    const auto* binding = Bindings.Find(Distortion);
    if (!binding) return false;
    const auto* texture = binding->Texture.Get();
    return GPixelFormats[texture ? texture->GetFormat() : PixelFormat(binding->Format)].NumComponents > 2;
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
        slot.bDistortion = definition.Name == Distortion;
        slot.bInUse = definition.ClearMode == TEXT("InUse");
        if (auto* texture = binding->Texture.Get())
        {
            slot.Pass.Format = texture->GetFormat();
            slot.Texture = texture->GameThread_GetRenderTargetResource();
        }
    }
    Registry->SetSlots(MoveTemp(slots));
}
