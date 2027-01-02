#include "LiberaCpuSpriteBatches.h"
#include "LiberaSpawnableRenderStateImpl.h"
#include "LiberaNativeRenderPrimitives.h"
#include "LiberaEffectPlay.h"
#include "Procedural/LiberaSpriteMaterials.h"
#include "Gpu/LiberaGpuCpuSprites.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CoreDelegates.h"
#include "Async/ParallelFor.h"
#include "SceneView.h"
#include "RenderingThread.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "liberafx/engine/Procedural/LbParticleMaterial.h"
#include "liberafx/engine/Renderer/LbDrawBatches.h"
#include <limits>

static TAutoConsoleVariable<int32> CVarLiberaBatchDraws(TEXT("libera.Render.BatchDraws"), 1,
    TEXT("#265: CPU sprites drawn through the GPU sprite chain by effects of one world share one primitive and one ")
    TEXT("chain per batch (same program, mesh, material values, basis, draw order). 0 = one per effect."),
    ECVF_Default);

namespace
{
uint64 Mix(uint64 hash, uint64 value)
{
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    return hash;
}

// Eight bytes at once: each draw makes its key every frame, and a CRC of each value was most of that (#394).
uint64 MixBytes(uint64 hash, const void* data, int32 bytes)
{
    const auto* from = static_cast<const uint8*>(data);
    for (; bytes > 0; from += sizeof(uint64), bytes -= sizeof(uint64))
    {
        auto part = uint64{};
        FMemory::Memcpy(&part, from, FMath::Min<int32>(bytes, sizeof(uint64)));
        hash = Mix(hash, part * 0x9ddfea08eb382d69ull);
    }
    return hash;
}

// The parameters a draw's own particle values set (the batch sets its own).
bool PerDrawParameter(const FMaterialParameterInfo& info)
{
    static const FName names[]{TEXT("ParticleValues"), TEXT("ParticleExtraValues"), TEXT("ParticleExtraCount"),
        TEXT("ParticleExtraWidth"), TEXT("ParticleValuesEnabled")};
    for (const auto& name : names)
        if (info.Name == name) return true;
    return false;
}

uint64 MaterialHash(const UMaterialInstanceDynamic* material)
{
    auto hash = uint64(reinterpret_cast<UPTRINT>(material ? material->Parent.Get() : nullptr));
    if (!material) return hash;
    for (const auto& value : material->ScalarParameterValues)
    {
        if (PerDrawParameter(value.ParameterInfo)) continue;
        hash = Mix(hash, GetTypeHash(value.ParameterInfo));
        hash = MixBytes(hash, &value.ParameterValue, sizeof value.ParameterValue);
    }
    for (const auto& value : material->VectorParameterValues)
    {
        hash = Mix(hash, GetTypeHash(value.ParameterInfo));
        hash = MixBytes(hash, &value.ParameterValue, sizeof value.ParameterValue);
    }
    for (const auto& value : material->DoubleVectorParameterValues)
    {
        hash = Mix(hash, GetTypeHash(value.ParameterInfo));
        hash = MixBytes(hash, &value.ParameterValue, sizeof value.ParameterValue);
    }
    for (const auto& value : material->TextureParameterValues)
    {
        if (PerDrawParameter(value.ParameterInfo)) continue;
        hash = Mix(hash, GetTypeHash(value.ParameterInfo));
        hash = Mix(hash, uint64(reinterpret_cast<UPTRINT>(value.ParameterValue.Get())));
    }
    return hash;
}

// A model: the material of each slot of its mesh. byValue: instances of one material with the same values count as the same one.
uint64 ModelHash(uint64 hash, const FLiberaCpuSpriteBatchMember& member, bool byValue)
{
    if (!member.bModel) return hash;
    hash = Mix(hash, uint64(member.ModelMaterials.Num()) + 1);
    if (member.bProcedural) return hash;
    for (const auto& material : member.ModelMaterials)
    {
        const auto* values = byValue ? Cast<UMaterialInstanceDynamic>(material.Get()) : nullptr;
        hash = Mix(hash, values ? MaterialHash(values) : uint64(reinterpret_cast<UPTRINT>(material.Get())));
    }
    return hash;
}

// Whether one instance sets a parameter the other does not (per-draw ones aside): then a copy of all is needed.
template<typename FValues>
bool SameParameters(const FValues& from, const FValues& to)
{
    auto count = 0;
    for (const auto& value : to) count += PerDrawParameter(value.ParameterInfo) ? 0 : 1;
    for (const auto& value : from)
    {
        if (PerDrawParameter(value.ParameterInfo)) continue;
        if (!to.ContainsByPredicate([&value](const auto& other) { return other.ParameterInfo == value.ParameterInfo; })) return false;
        --count;
    }
    return count == 0;
}

// Gives a batch's own instance the values of another of the same parent; only what changed goes to the renderer.
void CopyValues(const UMaterialInstanceDynamic& from, UMaterialInstanceDynamic& to)
{
    if (!from.DoubleVectorParameterValues.IsEmpty() || !to.DoubleVectorParameterValues.IsEmpty() ||
        !SameParameters(from.ScalarParameterValues, to.ScalarParameterValues) ||
        !SameParameters(from.VectorParameterValues, to.VectorParameterValues) ||
        !SameParameters(from.TextureParameterValues, to.TextureParameterValues))
    {
        to.CopyParameterOverrides(const_cast<UMaterialInstanceDynamic*>(&from));
        return;
    }
    for (const auto& value : from.ScalarParameterValues)
        if (!PerDrawParameter(value.ParameterInfo)) to.SetScalarParameterValueByInfo(value.ParameterInfo, value.ParameterValue);
    for (const auto& value : from.VectorParameterValues)
        if (!PerDrawParameter(value.ParameterInfo)) to.SetVectorParameterValueByInfo(value.ParameterInfo, value.ParameterValue);
    for (const auto& value : from.TextureParameterValues)
        if (!PerDrawParameter(value.ParameterInfo)) to.SetTextureParameterValueByInfo(value.ParameterInfo, value.ParameterValue);
}

int64 PrimitivesCreated = 0; // PrimitivesMade

struct FDrawBatch
{
    TUniquePtr<FLiberaNativeInstancedMeshPrimitive> Primitive;
    int32 Capacity = 0;
    TWeakObjectPtr<ULiberaEffectComponent> PrimitiveOwner;
    TStrongObjectPtr<UMaterialInstanceDynamic> Material;
    TSharedPtr<FLiberaGpuCpuSprites, ESPMode::ThreadSafe> Sprites;
    int32 Members = 0; // 0: not drawn now, kept for a while
    uint64 MaterialValues = 0; // the member key's, as its own material instance has them
    // One member draws exactly as its own primitive would (its placement, its measured box); several share the union.
    bool bSingle = true;
    // A Procedural Material batch: its own material instance (the first member's parameters) and values texture.
    LiberaCpuParticleRendering::FBatch Values;
    // The values texture's rows (grown with headroom, so a changing particle count does not recreate it each frame).
    int32 ValueRows = 0;
};

struct FWorldBatches
{
    TArray<TWeakPtr<FLiberaCpuSpriteBatchMember>> Members;
    // #574: Core says which members are a batch, in which order, and which batches go on (LbDrawBatches.h).
    TUniquePtr<liberafx::draw_batches::DrawBatches> Choice = MakeUnique<liberafx::draw_batches::DrawBatches>();
    TMap<uint64, TUniquePtr<FDrawBatch>> Batches; // by Core's number
    bool bDirty = false;
};

struct FRegistry
{
    TMap<TWeakObjectPtr<UWorld>, FWorldBatches> Worlds;
    UWorld* Collecting = nullptr;
    uint64 Serial = 0;
    FDelegateHandle EndOfFrame;
    FDelegateHandle Cleanup;

    FRegistry()
    {
        // A member released or hidden outside a completion (its effect ended or hid) rebuilds its batch at the end of
        // the frame, so nothing it drew stays.
        EndOfFrame = FWorldDelegates::OnWorldPreSendAllEndOfFrameUpdates.AddLambda([this](UWorld* world)
        {
            if (const auto* batches = Worlds.Find(world); batches && batches->bDirty) LiberaCpuSpriteBatches::Flush(world);
        });
        Cleanup = FWorldDelegates::OnWorldCleanup.AddLambda([this](UWorld* world, bool, bool)
        {
            if (auto* batches = Worlds.Find(world))
            {
                for (const auto& weak : batches->Members)
                    if (const auto member = weak.Pin()) member->DrawnBy = nullptr;
                Worlds.Remove(world);
            }
        });
    }
};

FRegistry& Registry()
{
    static FRegistry registry;
    return registry;
}

// The camera position in host world of a member's frame: its effect-space view translation through the basis.
FVector CameraOf(const FLiberaGpuCpuSpriteFrame& frame)
{
    const auto& basis = frame.EffectToHost;
    const FVector camera(frame.View.M[0][3], frame.View.M[1][3], frame.View.M[2][3]);
    FVector host;
    for (auto row = 0; row < 3; ++row)
        host[row] = basis.M[row][0] * camera.X + basis.M[row][1] * camera.Y + basis.M[row][2] * camera.Z;
    return frame.HostOrigin + host;
}

// What a batch's primitive is made of, for the member it is made for: a batch with this shape can draw the member whatever its
// material values are now. (An Engine Material is drawn with the member's own instance, so it is part of the shape.)
uint64 Shape(const FLiberaCpuSpriteBatchMember& member)
{
    const auto* material = member.Material.Get();
    const auto* drawn = member.bProcedural && material ? static_cast<const UObject*>(material->Parent.Get()) : material;
    auto hash = uint64(reinterpret_cast<UPTRINT>(member.Owner.Get()));
    for (const void* part : {static_cast<const void*>(drawn), static_cast<const void*>(member.Mesh.Get()),
             static_cast<const void*>(member.Placement.Anchor.Get())}) hash = Mix(hash, uint64(reinterpret_cast<UPTRINT>(part)));
    hash = ModelHash(hash, member, false);
    hash = Mix(hash, member.Sprites ? member.Sprites->ChainHash() : 0);
    const auto& placement = member.Placement;
    const int32 numbers[]{(member.bProcedural ? 1 : 0) | (member.bValues ? 2 : 0), int32(member.ExtraCount), member.ExtraFloats, placement.bSorted ? 1 : 0,
        placement.Order, placement.Group, placement.Priority, int32(placement.BoundsMode), placement.LodEntry, int32(placement.Views.Index)};
    hash = MixBytes(hash, numbers, sizeof numbers);
    hash = MixBytes(hash, &placement.Padding, sizeof placement.Padding);
    hash = MixBytes(hash, &placement.Center, sizeof placement.Center);
    hash = MixBytes(hash, &placement.Extent, sizeof placement.Extent);
    hash = Mix(hash, GetTypeHash(placement.View));
    for (const auto token : {placement.ViewToken, placement.LodToken, placement.FadeToken}) hash = Mix(hash, token.PrimIDValue);
    for (const auto key : placement.Views.Keys) hash = Mix(hash, key);
    return hash;
}

liberafx::draw_batches::Member Describe(const FLiberaCpuSpriteBatchMember& member)
{
    auto out = liberafx::draw_batches::Member{};
    out.draw = uint64(reinterpret_cast<UPTRINT>(&member));
    out.serial = member.Serial;
    out.chain = member.Chain;
    out.material = member.MaterialValues;
    out.view = member.View;
    out.shape = member.Shape;
    out.owner = uint64(reinterpret_cast<UPTRINT>(member.Owner.Get()));
    out.order = member.Placement.Order, out.group = member.Placement.Group, out.priority = member.Placement.Priority;
    out.variant = (member.Placement.bSorted ? 1u : 0u) | (member.bProcedural ? 2u : 0u) | (member.bValues ? 4u : 0u) | (member.ExtraCount << 3);
    const auto& frame = *member.Frame;
    const auto camera = CameraOf(frame);
    auto length = 0.0; // of the first row of the basis: engine units in a metre
    for (auto axis = 0; axis < 3; ++axis)
    {
        for (auto column = 0; column < 3; ++column) out.basis[axis * 3 + column] = frame.EffectToHost.M[axis][column];
        length += double(frame.EffectToHost.M[0][axis]) * frame.EffectToHost.M[0][axis];
        out.origin[axis] = frame.HostOrigin[axis];
        out.anchor[axis] = member.Anchor[axis];
        out.camera[axis] = camera[axis];
        if (member.Box.IsValid) out.boxMin[axis] = member.Box.Min[axis], out.boxMax[axis] = member.Box.Max[axis];
    }
    out.unitsPerMetre = FMath::Sqrt(length);
    for (auto lane = 0; lane < 4; ++lane) out.projection[lane] = frame.Projection[lane];
    out.boxed = member.Box.IsValid != 0;
    return out;
}

// #573: one table for the particles of every member, each member's slots one after the other. A member that the same primitive drew in the
// frame before says where its slots were then.
void GivePlaces(FLiberaGpuCpuSpriteFrame& frame, TConstArrayView<TSharedPtr<FLiberaCpuSpriteBatchMember>> members, const void* primitive)
{
    if (members.ContainsByPredicate([](const auto& member) { return member->Frame->Places.Num() != member->Frame->Count; })) return;
    auto rows = 0;
    for (const auto& member : members)
    {
        if (member->PlacesNow.Frame != GFrameCounter) member->PlacesBefore = member->PlacesNow; // else the batch is made again in this frame
        member->PlacesNow = {GFrameCounter, primitive, rows};
        const auto& before = member->PlacesBefore;
        if (!frame.Parts.IsEmpty())
            frame.PartPlaces.Emplace(before.Primitive == primitive && before.Frame + 1 == GFrameCounter ? before.First : INDEX_NONE, rows);
        rows += member->Frame->PlaceRows;
    }
    frame.PlaceRows = rows;
}

void Release(FDrawBatch& batch)
{
    batch.Primitive.Reset();
    batch.Capacity = 0;
}
}

FLiberaCpuSpriteBatchMember::~FLiberaCpuSpriteBatchMember()
{
    if (!IsInGameThread()) return;
    if (auto* batches = Registry().Worlds.Find(World)) batches->bDirty = true;
}

namespace LiberaCpuSpriteBatches
{
bool Collecting()
{
    return Registry().Collecting && CVarLiberaBatchDraws.GetValueOnGameThread() != 0;
}

FCollect::FCollect(UWorld* world) : World(world)
{
    Registry().Collecting = world;
}

FCollect::~FCollect()
{
    Registry().Collecting = nullptr;
    if (World) Flush(World);
}

void MakeKeys(FLiberaCpuSpriteBatchMember& member)
{
    auto hash = member.Sprites ? member.Sprites->ChainHash() : 0;
    hash = Mix(hash, uint64(reinterpret_cast<UPTRINT>(member.Mesh.Get())));
    if (member.Frame)
    {
        hash = Mix(hash, member.Frame->bParticleIndex ? 1 : 0);
        hash = MixBytes(hash, &member.Frame->MeshCentre, sizeof(FVector));
        hash = MixBytes(hash, &member.Frame->MeshExtent, sizeof(FVector));
    }
    member.Chain = hash;
    const auto& placement = member.Placement;
    hash = Mix(GetTypeHash(placement.View), placement.ViewToken.PrimIDValue);
    // #285: copies built per view batch with the same view's copies of other effects.
    hash = Mix(hash, uint64(placement.Views.Index));
    for (const auto key : placement.Views.Keys) hash = Mix(hash, key);
    member.View = hash;
    member.MaterialValues = ModelHash(MaterialHash(member.Material.Get()), member, true);
    member.Shape = Shape(member);
}

void Submit(const TSharedRef<FLiberaCpuSpriteBatchMember>& member)
{
    auto& registry = Registry();
    auto* world = registry.Collecting;
    if (!world) return;
    auto& batches = registry.Worlds.FindOrAdd(world);
    if (member->World.Get() != world)
    {
        member->World = world;
        batches.Members.Add(member);
    }
    member->Serial = ++registry.Serial;
}

void Touch(FLiberaCpuSpriteBatchMember& member)
{
    member.Serial = ++Registry().Serial;
    if (auto* batches = Registry().Worlds.Find(member.World)) batches->bDirty = true;
}

namespace
{
struct FViews
{
    uint64 Frame = 0;
    TArray<FConvexVolume> Current, Previous;
};
TMap<TWeakObjectPtr<const UWorld>, FViews>& Views()
{
    static TMap<TWeakObjectPtr<const UWorld>, FViews> views;
    return views;
}
}

void NoteView(const UWorld* world, const FSceneView& view)
{
    if (!world) return;
    auto& views = Views().FindOrAdd(world);
    if (views.Frame != GFrameCounter)
    {
        views.Previous = MoveTemp(views.Current);
        views.Current.Reset();
        views.Frame = GFrameCounter;
    }
    views.Current.Add(view.ViewFrustum);
}

TSharedPtr<FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe> BuildFrame(TConstArrayView<TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>> members)
{
    if (members.IsEmpty() || !members[0]) return nullptr;
    auto frame = MakeShared<FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>();
    const auto& head = *members[0];
    frame->View = head.View;
    frame->Draw = head.Draw;
    frame->EffectToHost = head.EffectToHost;
    frame->HostOrigin = head.HostOrigin;
    frame->Projection = head.Projection;
    frame->SizeScale = head.SizeScale;
    frame->QualityTier = head.QualityTier;
    frame->Finish = head.Finish;
    frame->Time = head.Time;
    frame->Clock = head.Clock;
    frame->bParticleIndex = head.bParticleIndex;
    frame->MeshCentre = head.MeshCentre;
    frame->MeshExtent = head.MeshExtent;
    frame->ParticleLayout = head.ParticleLayout;
    const auto words = int32(liberafx::gpu::gpuParticleWords(head.ParticleLayout));
    frame->Segments.Reserve(members.Num() * FLiberaGpuCpuSpriteFrame::kLbSegmentVectors);
    frame->Parts.Reserve(members.Num());
    auto count = 0;
    auto positions = liberafx::CpuSpriteGpuBox{};
    positions.valid = true;
    for (auto d = 0; d < 3; ++d)
    {
        positions.min[d] = std::numeric_limits<double>::max();
        positions.max[d] = std::numeric_limits<double>::lowest();
    }
    for (const auto& member : members)
    {
        // The members' particles stay in their own frames; the render thread gathers them (FLiberaGpuCpuSpriteFrame::Parts).
        if (!member || member->Particles.Num() != member->Count * words)
            return nullptr;
        if (!LiberaGpuCpuSpriteSegment(*member, head.HostOrigin, frame->Segments)) return nullptr;
        frame->Parts.Add(member);
        count += member->Count;
        // The position boxes relative to the batch origin (host units: the reach is measured past them).
        const auto shift = member->HostOrigin - head.HostOrigin;
        positions.valid &= member->Positions.valid;
        for (auto d = 0; d < 3; ++d)
        {
            positions.min[d] = FMath::Min(positions.min[d], member->Positions.min[d] + shift[d]);
            positions.max[d] = FMath::Max(positions.max[d], member->Positions.max[d] + shift[d]);
        }
    }
    frame->Count = count;
    frame->Positions = positions;
    return frame;
}

void Flush(UWorld* world)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(Libera_DrawBatches);
    auto* batches = Registry().Worlds.Find(world);
    if (!batches) return;
    batches->bDirty = false;
    // The live members that draw something now, and what Core compares of them.
    TArray<TSharedPtr<FLiberaCpuSpriteBatchMember>> drawn;
    TArray<liberafx::draw_batches::Member> described;
    drawn.Reserve(batches->Members.Num());
    described.Reserve(batches->Members.Num());
    for (auto index = batches->Members.Num() - 1; index >= 0; --index)
    {
        const auto member = batches->Members[index].Pin();
        if (!member || member->World.Get() != world)
        {
            batches->Members.RemoveAtSwap(index, EAllowShrinking::No);
            continue;
        }
        member->DrawnBy = nullptr;
        // #135: the views of the last rendered frame (this frame's have not set up yet).
        if (const auto* views = Views().Find(world))
        {
            const auto& last = views->Frame == GFrameCounter ? views->Previous : views->Current;
            auto seen = last.IsEmpty() || !member->Box.IsValid;
            for (auto view = 0; !seen && view < last.Num(); ++view)
                seen = last[view].IntersectBox(member->Box.GetCenter(), member->Box.GetExtent());
            member->bOnScreen = seen;
        }
        if (!member->bVisible || !member->Owner.IsValid() || !member->Frame || !member->Sprites || member->Frame->Count <= 0)
            continue;
        described.Add(Describe(*member));
        drawn.Add(member);
    }
    // Batches are kept and taken over when values change, not made again (#300): new ones all the time (primitive, and a Procedural
    // Material's instance and values texture, which wait for the garbage collector) used up the memory of the machine.
    auto& choice = *batches->Choice;
    if (!choice.group(described.GetData(), std::size_t(described.Num()), {})) return;
    for (const auto id : choice.released()) batches->Batches.Remove(id);
    for (const auto id : choice.hidden())
        if (const auto* found = batches->Batches.Find(id); found && *found)
        {
            (*found)->Members = 0;
            if ((*found)->Primitive) (*found)->Primitive->SetVisible(false);
        }
    for (const auto& chosen : choice.batches())
    {
        TArray<TSharedPtr<FLiberaCpuSpriteBatchMember>> members;
        members.Reserve(int32(chosen.count));
        for (auto index = chosen.first; index < chosen.first + chosen.count; ++index) members.Add(drawn[int32(choice.order()[index])]);
        auto& slot = batches->Batches.FindOrAdd(chosen.id);
        if (!slot) slot = MakeUnique<FDrawBatch>();
        auto& batch = *slot;
        const auto& first = *members[0];
        if (!chosen.changed && batch.Primitive)
        {
            for (const auto& member : members) member->DrawnBy = batch.Primitive.Get();
            continue;
        }
        batch.Members = members.Num();
        if (first.bProcedural && batch.Values.Material && batch.MaterialValues != first.MaterialValues)
        {
            CopyValues(*first.Material, *batch.Values.Material);
            batch.Values.BoundValuesMaterial = nullptr; // binds its own values again
            batch.MaterialValues = first.MaterialValues;
        }
        // One member draws its own frame; several draw one batch frame (FLiberaGpuCpuSpriteFrame::Segments).
        auto frame = ConstCastSharedRef<FLiberaGpuCpuSpriteFrame>(first.Frame.ToSharedRef());
        const auto boxKnown = chosen.boxed;
        const auto box = FBox(FVector(chosen.boxMin[0], chosen.boxMin[1], chosen.boxMin[2]), FVector(chosen.boxMax[0], chosen.boxMax[1], chosen.boxMax[2]));
        const auto anchor = FVector(chosen.anchor[0], chosen.anchor[1], chosen.anchor[2]);
        if (members.Num() > 1)
        {
            auto parts = TArray<TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>>{};
            for (const auto& member : members) parts.Add(member->Frame);
            const auto built = BuildFrame(parts);
            if (!built) continue;
            frame = built.ToSharedRef();
        }
        // The primitive: the first member's mesh and material; owned by a member's component for its world and
        // placement queries (re-made when that component leaves the batch).
        auto* owner = first.Owner.Get();
        const auto needed = FMath::Max(first.Sprites->InstanceCount(frame->Count), 1);
        const auto ownerStays = batch.PrimitiveOwner.IsValid() && members.ContainsByPredicate(
            [&batch](const TSharedPtr<FLiberaCpuSpriteBatchMember>& member) { return member->Owner == batch.PrimitiveOwner; });
        // A Procedural Material batch draws with its own material instance and the members' values in one texture.
        auto* drawMaterial = first.Material.Get();
        if (first.bProcedural)
        {
            // Every member's material has the same parent and values (the key), so one copy serves the batch.
            if (!batch.Values.Material)
            {
                auto* parent = first.Material ? first.Material->Parent.Get() : nullptr;
                auto* own = parent ? UMaterialInstanceDynamic::Create(parent, GetTransientPackage()) : nullptr;
                if (!own) continue;
                own->CopyParameterOverrides(first.Material.Get());
                batch.Values = LiberaCpuParticleRendering::FBatch{};
                batch.Values.Material.Reset(own);
                batch.MaterialValues = first.MaterialValues;
                Release(batch);
            }
            auto& values = batch.Values;
            auto total = 0;
            for (const auto& member : members) total += member->MaterialCount();
            if (first.bValues && total != frame->Count) continue;
            if (!first.bValues)
            {
                // The particles' colour, age and random are in the instances; the material reads nothing else (#394).
            }
            else if (first.ExtraCount == 0)
            {
                // The members' rows go to one texture: the render thread copies each member's values straight into the
                // locked texture (one copy, as a separate draw's upload); nothing is copied here.
                using namespace liberafx::procedural;
                const auto rows = int32(particleMaterialRows(total));
                if (batch.ValueRows < rows || batch.ValueRows > 2 * rows + 64) batch.ValueRows = rows + rows / 4 + 16;
                auto* texture = values.ParticleValuesTexture.Get();
                if (!texture || texture->GetSizeY() != batch.ValueRows)
                {
                    texture = UTexture2D::CreateTransient(kLbParticleMaterialWidth, batch.ValueRows, PF_A32B32G32R32F);
                    if (!texture) continue;
                    texture->SRGB = false; texture->Filter = TF_Nearest; texture->AddressX = texture->AddressY = TA_Clamp;
                    texture->UpdateResource();
                    values.ParticleValuesTexture.Reset(texture);
                }
                auto parts = MakeShared<TArray<TSharedPtr<const FLiberaCpuSpriteBatchMember::FMaterialData, ESPMode::ThreadSafe>>, ESPMode::ThreadSafe>();
                parts->Reserve(members.Num());
                for (const auto& member : members) parts->Add(member->MaterialData);
                ENQUEUE_RENDER_COMMAND(LiberaBatchParticleValues)([resource = texture->GetResource(), parts](FRHICommandListImmediate& commands)
                {
                    auto* rhi = resource ? resource->GetTexture2DRHI() : nullptr;
                    if (!rhi) return;
                    auto stride = uint32{};
                    auto* target = static_cast<uint8*>(commands.LockTexture2D(rhi, 0, RLM_WriteOnly, stride, false, false));
                    if (!target) return;
                    const auto rowBytes = SIZE_T(kLbParticleMaterialWidth) * 16;
                    TArray<int32> starts;
                    starts.SetNumUninitialized(parts->Num());
                    for (auto index = 0, at = 0; index < parts->Num(); ++index) { starts[index] = at; at += (*parts)[index]->Count; }
                    ParallelFor(parts->Num(), [&](int32 index)
                    {
                        const auto& part = *(*parts)[index];
                        const auto* source = reinterpret_cast<const uint8*>(part.Values());
                        // Logical byte offset in the rows (rowBytes each), placed at the texture's row stride.
                        auto from = SIZE_T(starts[index]) * sizeof(LiberaParticleMaterialValues);
                        auto left = SIZE_T(part.Count) * sizeof(LiberaParticleMaterialValues);
                        while (left)
                        {
                            const auto row = from / rowBytes, column = from % rowBytes;
                            const auto bytes = FMath::Min(left, rowBytes - column);
                            FMemory::Memcpy(target + row * stride + column, source, bytes);
                            source += bytes; from += bytes; left -= bytes;
                        }
                    }, EParallelForFlags::ForceSingleThread);
                    commands.UnlockTexture2D(rhi, 0, false, false);
                });
                if (values.BoundValuesMaterial != values.Material.Get() || values.BoundValuesTexture != texture)
                {
                    values.Material->SetTextureParameterValue(TEXT("ParticleValues"), texture);
                    values.Material->SetScalarParameterValue(TEXT("ParticleExtraCount"), 0);
                    values.Material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), 1);
                    values.BoundValuesMaterial = values.Material.Get();
                    values.BoundValuesTexture = texture;
                }
            }
            else
            {
                values.ParticleValues.Reset(total);
                values.ExtraValues.Reset();
                values.ExtraCount = first.ExtraCount;
                for (const auto& member : members)
                {
                    values.ParticleValues.Append(member->Values(), member->MaterialCount());
                    values.ExtraValues.Append(member->Extras);
                }
                values.BoundValuesMaterial = nullptr;
                if (!LiberaCpuParticleRendering::UploadMaterialValues(values)) continue;
                values.Material->SetScalarParameterValue(TEXT("ParticleValuesEnabled"), 1);
            }
            drawMaterial = values.Material.Get();
        }
        const auto single = members.Num() == 1;
        if (!batch.Primitive || batch.Capacity < needed || !ownerStays || batch.bSingle != single)
        {
            const auto capacity = LiberaCpuSpriteBatches::Capacity(needed);
            auto overrides = TArray<TObjectPtr<UMaterialInterface>>{};
            if (!first.bModel) overrides.Add(drawMaterial);
            for (const auto& material : first.ModelMaterials) overrides.Add(first.bProcedural ? drawMaterial : material.Get());
            auto created = MakeUnique<FLiberaNativeInstancedMeshPrimitive>();
            created->Placement = first.Placement;
            created->bVertexOffset = first.bVertexOffset;
            created->bSplitMirrored = first.bModel;
            if (!single)
            {
                created->Placement.BoundsMode = ELiberaBoundsMode::Legacy; // the members' boxes are resolved already
                created->Placement.BatchAnchor = anchor;
            }
            Release(batch);
            if (!owner || !created->CreateForCompute(*owner->FindPlay(), first.Mesh.Get(), overrides, capacity, first.ExtraFloats))
                continue;
            batch.Primitive = MoveTemp(created);
            ++PrimitivesCreated;
            batch.Capacity = capacity;
            batch.PrimitiveOwner = owner;
            batch.bSingle = single;
            batch.Material.Reset(first.Material.Get()); // keeps the drawn material alive with the primitive
        }
        batch.Sprites = first.Sprites;
        auto& primitive = *batch.Primitive;
        if (single)
        {
            primitive.SetComputeBounds(first.Measured.IsValid ? FBoxSphereBounds(first.Measured)
                : FLiberaNativeInstancedMeshPrimitive::SceneWideBounds());
        }
        else
        {
            primitive.Placement.BatchAnchor = anchor;
            primitive.SetComputeBounds(boxKnown ? FBoxSphereBounds(box) : FLiberaNativeInstancedMeshPrimitive::SceneWideBounds());
        }
        primitive.SetVisible(true);
        primitive.LiveInstanceCount = first.Sprites->InstanceCount(frame->Count);
        if (members.ContainsByPredicate([](const auto& member) { return member->bMirrored; })) primitive.ExpectMirrored();
        if (primitive.HasVelocity()) GivePlaces(*frame, members, &primitive);
        primitive.WriteShares([&](auto& part, const auto& share)
            { first.Sprites->Write(part.GetScene(), part.GetSceneDesc(), batch.Capacity, frame, share); });
        for (const auto& member : members) member->DrawnBy = &primitive;
    }
}

void AddOwnedStats(const ULiberaEffectComponent* owner, int32& primitives, int32& capacity, uint64& bytes)
{
    if (!owner) return;
    for (const auto& [key, value] : Registry().Worlds)
    {
        if (key.Get() != owner->GetWorld()) continue;
        for (const auto& [batchKey, batch] : value.Batches)
        {
            if (!batch || !batch->Primitive || batch->PrimitiveOwner.Get() != owner || batch->Members == 0) continue;
            ++primitives;
            capacity += batch->Primitive->GetAllocatedInstanceCapacity();
            bytes += batch->Primitive->SubmittedBytes;
        }
    }
}

int64 PrimitivesMade() { return PrimitivesCreated; }

void Stats(const UWorld* world, int32& batches, int32& members)
{
    batches = 0;
    members = 0;
    for (const auto& [key, value] : Registry().Worlds)
    {
        if (key.Get() != world) continue;
        for (const auto& [batchKey, batch] : value.Batches)
        {
            if (!batch || !batch->Primitive || batch->Members == 0) continue;
            ++batches;
            members += batch->Members;
        }
    }
}
}
