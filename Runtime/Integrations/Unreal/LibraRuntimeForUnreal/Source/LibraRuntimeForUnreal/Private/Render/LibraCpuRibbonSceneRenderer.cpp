#include "LibraCpuRibbonSceneRenderer.h"
#include "liberafx/internal/LbCpuRibbonPackageInternal.h"
#include "LibraNativeRenderPrimitives.h"
#include "LibraSpawnableComponent.h"
#include "LibraSpawnableRenderState.h"
#include "Materials/MaterialInterface.h"
#include "Misc/ScopeExit.h"
#include <algorithm>
#include <array>
#include <iterator>
#if WITH_EDITOR
#include "ProceduralMeshComponent.h"
#include "GameFramework/Actor.h"
#endif
#include <limits>
#include <utility>

namespace
{
bool RepresentableTransform(const FMatrix& matrix, FTransform& output)
{
    const auto candidate = FTransform(matrix);
    if (candidate.ContainsNaN() || !candidate.ToMatrixWithScale().Equals(matrix, 0.001))
    {
        return false;
    }
    output = candidate;
    return true;
}
}

FLibraCpuRibbonSceneRenderer::FLibraCpuRibbonSceneRenderer() = default;

bool FLibraCpuRibbonSceneRenderer::IsSupportedDirectTransform(const FMatrix& matrix)
{
    const auto determinant = matrix.Determinant();
    return !matrix.ContainsNaN() && FMath::IsFinite(determinant) &&
        FMath::Abs(determinant) > UE_SMALL_NUMBER &&
        matrix.M[0][3] == 0 && matrix.M[1][3] == 0 &&
        matrix.M[2][3] == 0 && matrix.M[3][3] == 1;
}

FLibraCpuRibbonSceneRenderer::~FLibraCpuRibbonSceneRenderer()
{
    check(IsInGameThread());
    // Queued swaps borrow Slot arrays. Primitive removal waits for those
    // render commands before the arrays themselves are destroyed.
    Primitive.Reset();
    Remove();
}

bool FLibraCpuRibbonSceneRenderer::CreateDirect(ULibraSpawnableComponent& owner,
    const FLibraPrivateCpuRibbonMaterialApproval& approval,
    int32 vertexCapacity, int32 indexCapacity, FString& error)
{
    check(IsInGameThread());
    if (Primitive || DirectScene || vertexCapacity < 0 || vertexCapacity > 1000000 ||
        indexCapacity < 0 || indexCapacity > 3000000 ||
        static_cast<uint32>(vertexCapacity) > LibraPrivateCpuRibbonSceneLimits::MaximumVerticesPerFrame ||
        static_cast<uint32>(indexCapacity) > LibraPrivateCpuRibbonSceneLimits::MaximumIndicesPerFrame)
    {
        error = TEXT("CPU Ribbon direct scene capacity is unsupported.");
        return false;
    }
    for (auto& slot : Slots)
    {
        slot.Direct = true;
        slot.MaterialOnly = false;
        slot.DirectVertices.Reserve(vertexCapacity);
        slot.Indices.Reserve(indexCapacity);
        slot.VertexCapacity = vertexCapacity;
        slot.IndexCapacity = indexCapacity;
    }
    DirectScene = BeginPrivateCpuRibbonScene(owner.GetWorld(), approval, error);
    if (DirectScene.IsValid())
    {
        SharedOwner = &owner;
        SharedWorld = owner.GetWorld();
    }
    return DirectScene.IsValid();
}

#if WITH_EDITOR
bool FLibraCpuRibbonSceneRenderer::CreateMaterialPreview(ULibraSpawnableComponent& owner,
    UMaterialInterface& material, int32 vertexCapacity, int32 indexCapacity, FString& error)
{
    check(IsInGameThread());
    auto* actor = owner.GetOwner();
    auto* world = owner.GetWorld();
    if (Primitive || DirectScene || PreviewMesh.IsValid() || !actor || !world ||
        world->WorldType != EWorldType::PIE || vertexCapacity < 0 || vertexCapacity > 1000000 ||
        indexCapacity < 0 || indexCapacity > 3000000 || material.GetBlendMode() != BLEND_Translucent)
    {
        error = TEXT("CPU Ribbon material preview requires a PIE actor, translucent material and supported capacity.");
        return false;
    }
    for (auto& slot : Slots)
    {
        slot.Direct = false;
        slot.MaterialOnly = true;
        slot.MaterialVertices.Reserve(vertexCapacity);
        slot.Indices.Reserve(indexCapacity);
        slot.VertexCapacity = vertexCapacity;
        slot.IndexCapacity = indexCapacity;
    }
    auto* mesh = NewObject<UProceduralMeshComponent>(actor, NAME_None, RF_Transient);
    if (!mesh)
    {
        error = TEXT("CPU Ribbon material preview mesh could not be created.");
        return false;
    }
    PreviewMesh.Reset(mesh);
    mesh->SetMobility(EComponentMobility::Movable);
    mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    mesh->SetCastShadow(false);
    mesh->SetVisibility(false);
    mesh->SetMaterial(0, &material);
    mesh->RegisterComponentWithWorld(world);
    if (!mesh->IsRegistered())
    {
        error = TEXT("CPU Ribbon material preview mesh could not be registered.");
        Remove();
        return false;
    }
    // A shared white Sprite may follow this explicit PIE preview only.
    SharedOwner = &owner;
    SharedWorld = world;
    return true;
}

auto FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(UProceduralMeshComponent& mesh,
    const FSlot& slot, const FTransform& transform, bool visible) -> EPreviewMeshWrite
{
    auto scratch = FPreviewScratch{};
    return UpdateMaterialPreviewMesh(mesh, slot, transform, visible, scratch);
}

auto FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(UProceduralMeshComponent& mesh,
    const FSlot& slot, const FTransform& transform, bool visible, FPreviewScratch& scratch) -> EPreviewMeshWrite
{
    check(IsInGameThread());
    if (transform.ContainsNaN() || slot.Indices.Num() % 3 != 0)
    {
        return EPreviewMeshWrite::Rejected;
    }
    const auto vertexCount = slot.MaterialVertices.Num();
    auto* section = mesh.GetProcMeshSection(0);
    auto canUpdate = section && !slot.Indices.IsEmpty() &&
        section->ProcVertexBuffer.Num() == vertexCount &&
        section->ProcIndexBuffer.Num() == slot.Indices.Num() &&
        !section->bEnableCollision && section->bSectionVisible;
    // One pass per triangle: range, degeneracy and topology equality. Any
    // failure rejects the whole frame, as the former separate passes did.
    const auto limit = static_cast<uint32>(vertexCount);
    for (auto index = 0; index < slot.Indices.Num(); index += 3)
    {
        const auto first = slot.Indices[index];
        const auto second = slot.Indices[index + 1];
        const auto third = slot.Indices[index + 2];
        if (first >= limit || second >= limit || third >= limit ||
            first == second || first == third || second == third)
        {
            return EPreviewMeshWrite::Rejected;
        }
        if (canUpdate &&
            (section->ProcIndexBuffer[index] != first || section->ProcIndexBuffer[index + 1] != second ||
             section->ProcIndexBuffer[index + 2] != third))
        {
            canUpdate = false;
        }
    }
    if (slot.Indices.IsEmpty())
    {
        mesh.SetWorldTransform(transform);
        if (section && (!section->ProcVertexBuffer.IsEmpty() || !section->ProcIndexBuffer.IsEmpty() ||
            section->bEnableCollision || !section->bSectionVisible))
        {
            mesh.ClearMeshSection(0);
        }
        mesh.SetVisibility(visible);
        return EPreviewMeshWrite::Empty;
    }
    if (canUpdate)
    {
        // CreateMeshSection resets the attributes we do not author. If
        // someone altered them, recreate rather than retain stale data.
        const auto defaults = FProcMeshVertex{};
        for (const auto& vertex : section->ProcVertexBuffer)
        {
            if (vertex.Normal != defaults.Normal ||
                vertex.Tangent.TangentX != defaults.Tangent.TangentX ||
                vertex.Tangent.bFlipTangentY != defaults.Tangent.bFlipTangentY ||
                vertex.UV1 != defaults.UV1 || vertex.UV2 != defaults.UV2 || vertex.UV3 != defaults.UV3)
            {
                canUpdate = false;
                break;
            }
        }
    }
    auto& positions = scratch.Positions;
    auto& colors = scratch.Colors;
    auto& uvs = scratch.Uvs;
    positions.Reset(vertexCount);
    colors.Reset(vertexCount);
    uvs.Reset(vertexCount);
    for (const auto& vertex : slot.MaterialVertices)
    {
        positions.Emplace(vertex.position[0], vertex.position[1], vertex.position[2]);
        colors.Emplace(vertex.color[0], vertex.color[1], vertex.color[2], vertex.color[3]);
        uvs.Emplace(vertex.uv[0], vertex.uv[1]);
    }
    mesh.SetWorldTransform(transform);
    auto result = EPreviewMeshWrite::Updated;
    if (canUpdate)
    {
        // UE copies the vertex data for its render-thread update, or keeps
        // it in the component when the scene proxy is pending recreation.
        mesh.UpdateMeshSection_LinearColor(0, positions, {}, uvs, colors, {}, false);
    }
    else
    {
        auto& triangles = scratch.Triangles;
        triangles.Reset(slot.Indices.Num());
        for (const auto index : slot.Indices)
        {
            triangles.Add(static_cast<int32>(index));
        }
        // The UE component copies the section and owns its render state.
        // Its color buffer is linear 8-bit, not the cooked float format.
        mesh.CreateMeshSection_LinearColor(0, positions, triangles, {}, uvs, colors, {},
            false, false);
        result = EPreviewMeshWrite::Rebuilt;
    }
    mesh.SetVisibility(visible);
    return result;
}

bool FLibraCpuRibbonSceneRenderer::IsMaterialPreviewCurrent(const UMaterialInterface& material) const
{
    check(IsInGameThread());
    return IsValid(PreviewMesh.Get()) && PreviewMesh->IsRegistered() &&
        PreviewMesh->GetMaterial(0) == &material;
}

bool FLibraCpuRibbonSceneRenderer::CreateColorPreview(ULibraSpawnableComponent& owner,
    UObject* source, UObject* project, const std::shared_ptr<FLibraPrivateCpuRibbonApprovalEpoch>& epoch,
    int32 vertexCapacity, int32 indexCapacity, FString& error)
{
    check(IsInGameThread());
    if (Primitive || DirectScene || vertexCapacity < 0 || indexCapacity < 0 ||
        static_cast<uint32>(vertexCapacity) > LibraPrivateCpuRibbonSceneLimits::MaximumVerticesPerFrame ||
        static_cast<uint32>(indexCapacity) > LibraPrivateCpuRibbonSceneLimits::MaximumIndicesPerFrame)
    {
        error = TEXT("CPU Ribbon color-only preview capacity is unsupported.");
        return false;
    }
    for (auto& slot : Slots)
    {
        slot.Direct = true;
        slot.MaterialOnly = false;
        slot.DirectVertices.Reserve(vertexCapacity);
        slot.Indices.Reserve(indexCapacity);
        slot.VertexCapacity = vertexCapacity;
        slot.IndexCapacity = indexCapacity;
    }
    DirectScene = BeginPrivateCpuRibbonColorPreview(owner.GetWorld(), source, project, epoch, 1, error);
    return DirectScene.IsValid();
}
#endif

bool FLibraCpuRibbonSceneRenderer::Create(ULibraSpawnableComponent& owner,
    UMaterialInterface& material, const FTransform& worldTransform,
    int32 vertexCapacity, int32 indexCapacity)
{
    check(IsInGameThread());
    if (Primitive || vertexCapacity < 0 || vertexCapacity > 1000000 ||
        indexCapacity < 0 || indexCapacity > 3000000 || worldTransform.ContainsNaN() ||
        worldTransform.GetScale3D().GetAbsMin() <= UE_SMALL_NUMBER ||
        material.GetBlendMode() != BLEND_Translucent)
    {
        return false;
    }
    for (auto& slot : Slots)
    {
        slot.Direct = false;
        slot.MaterialOnly = false;
        slot.Vertices.Reserve(vertexCapacity);
        slot.MaterialVertices.Reserve(vertexCapacity);
        slot.Indices.Reserve(indexCapacity);
        slot.VertexCapacity = vertexCapacity;
        slot.IndexCapacity = indexCapacity;
    }
    auto primitive = MakeUnique<FLibraNativeFlexiblePlanePrimitive>();
    auto failure = std::make_shared<std::atomic<bool>>(false);
    if (!primitive->Create(owner, &material, worldTransform, nullptr, failure))
    {
        return false;
    }
    MaterialFailure = std::move(failure);
    Primitive = MoveTemp(primitive);
    return true;
}

bool FLibraCpuRibbonSceneRenderer::Copy(void* context,
    const liberafx::topology::CpuRibbonCpuStamp& stamp, liberafx::RenderBatch batch) noexcept
{
    auto& slot = *static_cast<FSlot*>(context);
    slot.Vertices.Reset();
    slot.MaterialVertices.Reset();
    slot.DirectVertices.Reset();
    slot.DirectBounds = FBox(ForceInit);
    slot.Indices.Reset();
    slot.Stamp = {};
    if (!stamp.copySerial || batch.count > 1 ||
        ((stamp.epoch == 0 || stamp.geometryRevision == 0) &&
            (stamp.epoch != 0 || stamp.geometryRevision != 0 || batch.count != 0)) ||
        (batch.count && !batch.commands))
    {
        return false;
    }
    if (!batch.count)
    {
        slot.Stamp = stamp;
        return true;
    }
    const auto& command = batch.commands[0];
    if (command.primitive != liberafx::Primitive::Triangles ||
        command.vertexCount > static_cast<std::size_t>(slot.VertexCapacity) ||
        command.indexCount > static_cast<std::size_t>(slot.IndexCapacity) ||
        (command.vertexCount && !command.vertices) ||
        (command.indexCount && !command.indices) || command.indexCount % 6 != 0 ||
        command.vertexCount % 2 != 0)
    {
        return false;
    }
    // The fixed sequential policy emits complete, separate two-vertex strips.
    // Check their layout explicitly rather than infer connectivity from points.
    auto nextVertex = std::size_t{};
    auto index = std::size_t{};
    while (index < command.indexCount)
    {
        const auto first = nextVertex;
        auto last = first;
        do
        {
            if (last + 3 >= command.vertexCount || command.indices[index] != last ||
                command.indices[index + 1] != last + 1 || command.indices[index + 2] != last + 2 ||
                command.indices[index + 3] != last + 2 || command.indices[index + 4] != last + 1 ||
                command.indices[index + 5] != last + 3)
            {
                return false;
            }
            last += 2;
            index += 6;
        } while (index < command.indexCount && command.indices[index] == last);
        nextVertex = last + 2;
        for (auto pair = first; pair <= last; pair += 2)
        {
            const auto other = pair < last ? pair + 2 : pair - 2;
            const auto& left = command.vertices[pair];
            const auto& right = command.vertices[pair + 1];
            const auto& neighborLeft = command.vertices[other];
            const auto& neighborRight = command.vertices[other + 1];
            for (auto component = 0u; component < 3; ++component)
            {
                if (!FMath::IsFinite(left.position[component]) ||
                    !FMath::IsFinite(right.position[component]) ||
                    !FMath::IsFinite(neighborLeft.position[component]) ||
                    !FMath::IsFinite(neighborRight.position[component]))
                {
                    return false;
                }
            }
            auto tangent = FVector3f(
                (neighborLeft.position[0] + neighborRight.position[0]) - (left.position[0] + right.position[0]),
                (neighborLeft.position[1] + neighborRight.position[1]) - (left.position[1] + right.position[1]),
                (neighborLeft.position[2] + neighborRight.position[2]) - (left.position[2] + right.position[2]));
            auto side = FVector3f(right.position[0] - left.position[0],
                right.position[1] - left.position[1], right.position[2] - left.position[2]);
            if (tangent.ContainsNaN() || side.ContainsNaN())
            {
                return false;
            }
            if (other < pair)
            {
                tangent = -tangent;
            }
            auto normal = FVector3f{};
            if (!slot.Direct && !slot.MaterialOnly)
            {
                tangent = tangent.GetSafeNormal();
                side = side.GetSafeNormal();
                normal = FVector3f::CrossProduct(side, tangent).GetSafeNormal();
                if (tangent.IsNearlyZero())
                {
                    tangent = FVector3f(1, 0, 0);
                }
                if (normal.IsNearlyZero())
                {
                    normal = FVector3f(0, 0, 1);
                }
            }
            for (auto lane = 0u; lane < 2; ++lane)
            {
                const auto& vertex = command.vertices[pair + lane];
                if (!FMath::IsFinite(vertex.uv[0]) || !FMath::IsFinite(vertex.uv[1]))
                {
                    return false;
                }
                for (auto component = 0u; component < 4; ++component)
                {
                    if (!FMath::IsFinite(vertex.color[component]) ||
                        vertex.color[component] < 0 || vertex.color[component] > 1)
                    {
                        return false;
                    }
                }
                if (slot.Direct)
                {
                    auto output = FLibraPrivateCpuRibbonSceneVertex{};
                    output.Position = FVector3f(vertex.position[0], vertex.position[1], vertex.position[2]);
                    output.Color = FVector4f(vertex.color[0], vertex.color[1], vertex.color[2], vertex.color[3]);
                    output.UV0 = FVector2f(vertex.uv[0], vertex.uv[1]);
                    slot.DirectVertices.Add(output);
                    slot.DirectBounds += FVector(output.Position);
                }
                else
                {
                    if (!slot.MaterialOnly)
                    {
                        slot.Vertices.Emplace(FVector3f(vertex.position[0], vertex.position[1], vertex.position[2]),
                            tangent, normal, FVector2f(vertex.uv[0], vertex.uv[1]),
                            FLinearColor(vertex.color[0], vertex.color[1], vertex.color[2], vertex.color[3]).ToFColor(false));
                    }
                    slot.MaterialVertices.Add(vertex);
                }
            }
        }
    }
    if (nextVertex != command.vertexCount)
    {
        return false;
    }
    if (command.indexCount)
    {
        slot.Indices.Append(command.indices, static_cast<int32>(command.indexCount));
    }
    slot.Stamp = stamp;
    return true;
}

auto FLibraCpuRibbonSceneRenderer::Advance(liberafx::topology::CpuRibbonCpuConsumer& consumer,
    const uint8 systemId[16], double widthScale, liberafx::topology::RibbonMode mode,
    const std::vector<liberafx::topology::RibbonProfileKey>& profileKeys,
    bool waveEnabled, liberafx::topology::RibbonWidthWave wave,
    const liberafx::DrawCommand& draw,
    const liberafx::topology::CpuRibbonFrameInputs& inputs, double at, double delta,
    const FMatrix& worldTransform, bool visible, bool& retryable,
    FLibraSpawnableRenderState* sharedSprite) -> liberafx::Result
{
    check(IsInGameThread());
    retryable = false;
    auto sharedAccepted = false;
    ON_SCOPE_EXIT {
        if (sharedSprite && !sharedAccepted && !retryable)
        {
            Remove();
            sharedSprite->RetirePrivateSharedCpuSprites();
            consumer.closeFrameAdmission();
        }
    };
    const auto identity = liberafx::DrawCommand{};
    auto hasPreviewMesh = false;
#if WITH_EDITOR
    hasPreviewMesh = IsValid(PreviewMesh.Get()) && PreviewMesh->IsRegistered();
#endif
    if ((!Primitive && !DirectScene && !hasPreviewMesh) || HasMaterialFailure() || !systemId ||
        (sharedSprite && !SharedBindingCurrent(*sharedSprite)) ||
        (sharedSprite && !sharedSprite->PrivateCpuSpriteMaterialCurrent()) ||
        !IsSupportedDirectTransform(worldTransform) ||
        !FMath::IsFinite(widthScale) || widthScale < 0 || widthScale > 10000 ||
        (mode != liberafx::topology::RibbonMode::Single && mode != liberafx::topology::RibbonMode::Cross) ||
        (waveEnabled && (profileKeys.empty() || liberafx::topology::validateRibbonWidthWave(wave) != liberafx::Result::Ok)) ||
        draw.material.value == 0 || draw.texture.value != 0 || draw.geometry.value != 0 ||
        draw.blend != liberafx::BlendMode::Alpha || !draw.depthTest || draw.depthWrite ||
        draw.sortKey != 0)
    {
        return liberafx::Result::InvalidArgument;
    }
    for (auto index = 0u; index < UE_ARRAY_COUNT(draw.transform); ++index)
    {
        if (draw.transform[index] != identity.transform[index])
        {
            return liberafx::Result::InvalidArgument;
        }
    }
    for (auto value : draw.tint)
    {
        if (value != 1)
        {
            return liberafx::Result::InvalidArgument;
        }
    }
    auto selected = INDEX_NONE;
    for (auto attempt = 0; attempt < UE_ARRAY_COUNT(Slots); ++attempt)
    {
        const auto index = (NextSlot + attempt) % UE_ARRAY_COUNT(Slots);
        if (Slots[index].UploadFence.IsFenceComplete())
        {
            selected = index;
            break;
        }
    }
    if (selected == INDEX_NONE)
    {
        retryable = true;
        return liberafx::Result::Busy;
    }
    auto& slot = Slots[selected];
    // The render-thread swap returns the proxy's previous buffers to this
    // slot; their capacity can initially be smaller than our configured cap.
    if (!slot.Direct && !slot.MaterialOnly)
    {
        slot.Vertices.Reserve(slot.VertexCapacity);
    }
    slot.Indices.Reserve(slot.IndexCapacity);
    auto ticket = std::uint64_t{};
    auto result = consumer.reserveDetachedCopy(selected, ticket);
    if (result != liberafx::Result::Ok)
    {
        retryable = result == liberafx::Result::Busy;
        return result;
    }
    result = consumer.advanceReserved(ticket, at, delta, inputs);
    if (result != liberafx::Result::Ok)
    {
        // A pre-advance Busy can still be abandoned. If the consumer has
        // quarantined an uncertain partial advance it deliberately retains it.
        const auto abandoned = consumer.abandonFrame(ticket);
        if (abandoned != liberafx::Result::Ok)
        {
            Remove();
            consumer.closeFrameAdmission();
        }
        retryable = result == liberafx::Result::Busy && abandoned == liberafx::Result::Ok;
        return result;
    }
    const auto options = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (profileKeys.empty())
    {
        result = consumer.prepareFrame(ticket, systemId, widthScale, options, mode, draw, Copy, &slot);
    }
    else
    {
        const auto profile = liberafx::topology::RibbonProfile{profileKeys.data(), profileKeys.size()};
        result = waveEnabled
            ? consumer.prepareFrame(ticket, systemId, widthScale, options, mode, profile,
                liberafx::topology::internal::cpuRibbonProfileSampling, wave, draw, Copy, &slot)
            : consumer.prepareFrame(ticket, systemId, widthScale, options, mode, profile,
                liberafx::topology::internal::cpuRibbonProfileSampling, draw, Copy, &slot);
    }
    if (result != liberafx::Result::Ok)
    {
        if (!profileKeys.empty())
        {
            DirectError = result == liberafx::Result::InsufficientWork
                ? TEXT("CPU Ribbon distance profile exceeded a fixed geometry or topology capacity; playback stopped.")
                : TEXT("CPU Ribbon distance profile geometry failed; playback stopped without a substitute.");
        }
        Remove();
        consumer.closeFrameAdmission();
        return result;
    }
    if (sharedSprite)
    {
        auto& particles = SharedParticles;
        auto particleCount = std::size_t{};
        auto required = std::size_t{};
        auto stamp = liberafx::topology::CpuRibbonCpuStamp{};
        auto time = liberafx::EffectTimeSnapshot{};
        result = consumer.copyPreparedParticles(ticket, particles.data(), particles.size(),
            particleCount, required, stamp, &time);
        const auto sameStream = stamp.epoch == 0 ||
            (stamp.stream.target.hostGeneration == slot.Stamp.stream.target.hostGeneration &&
             stamp.stream.target.scope.kind == slot.Stamp.stream.target.scope.kind &&
             stamp.stream.target.scope.instanceId == slot.Stamp.stream.target.scope.instanceId &&
             std::equal(std::begin(stamp.stream.target.scope.containerId),
                 std::end(stamp.stream.target.scope.containerId), slot.Stamp.stream.target.scope.containerId) &&
             std::equal(std::begin(stamp.stream.systemId), std::end(stamp.stream.systemId),
                 slot.Stamp.stream.systemId));
        if (result != liberafx::Result::Ok || particleCount != required || !sameStream ||
            stamp.epoch != slot.Stamp.epoch || stamp.geometryRevision != slot.Stamp.geometryRevision ||
            stamp.copySerial != slot.Stamp.copySerial)
        {
            DirectError = TEXT("CPU Ribbon and Sprite could not stage the same particle epoch.");
            return result == liberafx::Result::Ok ? liberafx::Result::InvalidHandle : result;
        }
        auto words = std::array<uint32, 4>{};
        for (auto index = 0; index < 4; ++index)
        {
            for (auto byte = 0; byte < 4; ++byte)
            {
                words[index] = (words[index] << 8) | systemId[index * 4 + byte];
            }
        }
        if (!sharedSprite->StagePrivateSharedCpuSprite(time.effectTime, particles.data(), particleCount,
            FGuid(words[0], words[1], words[2], words[3]), worldTransform, visible))
        {
            DirectError = TEXT("Shared CPU Sprite staging failed; both draws were retired.");
            return liberafx::Result::NotReady;
        }
    }
    const auto publishShared = [&]() -> liberafx::Result {
        if (sharedSprite && !sharedSprite->PublishPrivateSharedCpuSprite())
        {
            DirectError = TEXT("Shared CPU Sprite publication failed; both draws were retired.");
            return liberafx::Result::NotReady;
        }
        sharedAccepted = true;
        return liberafx::Result::Ok;
    };
    if (DirectScene)
    {
        if (DirectSerial == (std::numeric_limits<uint64>::max)())
        {
            DirectError = TEXT("CPU Ribbon presentation serial exhausted.");
            Remove();
            consumer.closeFrameAdmission();
            return liberafx::Result::CounterOverflow;
        }
        // The detached copy is fully owned by the GT slot. Finish Core's
        // ticket before making the frame visible to the render thread; a
        // rejected Submit after this point stops the whole scope.
        result = consumer.publishDetachedCopy(ticket);
        if (result != liberafx::Result::Ok)
        {
            Remove();
            consumer.closeFrameAdmission();
            return result;
        }
        if (!SubmitPrivateCpuRibbonScene(DirectScene, slot.DirectVertices, slot.Indices, worldTransform,
                visible, DirectSerial + 1, DirectError))
        {
            Remove();
            consumer.closeFrameAdmission();
            return liberafx::Result::NotReady;
        }
        ++DirectSerial;
        DirectTransform = worldTransform;
        DirectVisible = visible;
        DirectHasFrame = true;
        DirectLocalBounds = slot.DirectBounds.IsValid
            ? FBoxSphereBounds(slot.DirectBounds) : FBoxSphereBounds(ForceInit);
        DirectBounds = DirectLocalBounds.TransformBy(worldTransform);
        NextSlot = (selected + 1) % UE_ARRAY_COUNT(Slots);
        return publishShared();
    }
    else
    {
        auto legacyTransform = FTransform{};
        if (!RepresentableTransform(worldTransform, legacyTransform))
        {
            DirectError = TEXT("CPU Ribbon material preview does not support a sheared transform.");
            Remove();
            consumer.closeFrameAdmission();
            consumer.abandonFrame(ticket);
            return liberafx::Result::InvalidArgument;
        }
#if WITH_EDITOR
        if (hasPreviewMesh)
        {
            result = consumer.publishDetachedCopy(ticket);
            if (result != liberafx::Result::Ok)
            {
                Remove();
                consumer.closeFrameAdmission();
                return result;
            }
            if (UpdateMaterialPreviewMesh(*PreviewMesh, slot, legacyTransform, visible, PreviewScratch) ==
                EPreviewMeshWrite::Rejected)
            {
                DirectError = TEXT("CPU Ribbon material preview geometry is invalid.");
                Remove();
                consumer.closeFrameAdmission();
                return liberafx::Result::InvalidArgument;
            }
            NextSlot = (selected + 1) % UE_ARRAY_COUNT(Slots);
            return publishShared();
        }
#endif
        // A material-only slot never builds the legacy vertices; it can only
        // be presented through the preview mesh, never this primitive.
        if (slot.MaterialOnly || !Primitive ||
            !Primitive->SetGeometry(slot.Vertices, slot.Indices, slot.UploadFence, legacyTransform))
        {
            Remove();
            consumer.closeFrameAdmission();
            consumer.abandonFrame(ticket);
            return liberafx::Result::NotReady;
        }
    }
    result = consumer.publishDetachedCopy(ticket);
    if (result != liberafx::Result::Ok)
    {
        Remove();
        consumer.closeFrameAdmission();
        return result;
    }
    NextSlot = (selected + 1) % UE_ARRAY_COUNT(Slots);
    return publishShared();
}

bool FLibraCpuRibbonSceneRenderer::HasMaterialFailure() const
{
    if (DirectScene)
    {
        const auto status = GetPrivateCpuRibbonSceneStatus(DirectScene);
        return status.Phase == ELibraPrivateCpuRibbonScenePhase::Failed ||
            status.Phase == ELibraPrivateCpuRibbonScenePhase::Stopped;
    }
    return MaterialFailure && MaterialFailure->load(std::memory_order_acquire);
}

bool FLibraCpuRibbonSceneRenderer::SharedBindingCurrent(const FLibraSpawnableRenderState& sprite) const
{
    check(IsInGameThread());
    auto hasScene = DirectScene.IsValid();
#if WITH_EDITOR
    if (!hasScene && IsValid(PreviewMesh.Get()) && PreviewMesh->IsRegistered())
    {
        hasScene = SharedWorld.IsValid() && SharedWorld->WorldType == EWorldType::PIE &&
            PreviewMesh->GetWorld() == SharedWorld.Get();
    }
#endif
    return hasScene && SharedOwner.IsValid() && SharedWorld.IsValid() &&
        SharedOwner->GetWorld() == SharedWorld.Get() && sprite.UsesOwner(SharedOwner.Get());
}

FString FLibraCpuRibbonSceneRenderer::GetDirectError() const
{
    if (DirectScene)
    {
        return GetPrivateCpuRibbonSceneStatus(DirectScene).Error;
    }
    return DirectError;
}

void FLibraCpuRibbonSceneRenderer::SetVisible(bool visible)
{
    check(IsInGameThread());
    if (Primitive)
    {
        Primitive->SetVisible(visible);
    }
}

bool FLibraCpuRibbonSceneRenderer::SetPresentation(const FMatrix& worldTransform, bool visible)
{
    check(IsInGameThread());
    auto hasPreviewMesh = false;
#if WITH_EDITOR
    hasPreviewMesh = IsValid(PreviewMesh.Get()) && PreviewMesh->IsRegistered();
#endif
    if ((!Primitive && !DirectScene && !hasPreviewMesh) || !IsSupportedDirectTransform(worldTransform))
    {
        return false;
    }
    if (DirectScene)
    {
        if (!DirectHasFrame || HasMaterialFailure())
        {
            return false;
        }
        if (DirectTransform.Equals(worldTransform, 0.0) && DirectVisible == visible)
        {
            return true;
        }
        if (DirectSerial == (std::numeric_limits<uint64>::max)() ||
            !SetPrivateCpuRibbonScenePresentation(DirectScene, worldTransform, visible,
                DirectSerial + 1, DirectError))
        {
            return false;
        }
        ++DirectSerial;
        DirectBounds = DirectLocalBounds.TransformBy(worldTransform);
        DirectTransform = worldTransform;
        DirectVisible = visible;
        return true;
    }
    auto legacyTransform = FTransform{};
    if (!RepresentableTransform(worldTransform, legacyTransform))
    {
        DirectError = TEXT("CPU Ribbon material preview does not support a sheared transform.");
        return false;
    }
#if WITH_EDITOR
    if (hasPreviewMesh)
    {
        PreviewMesh->SetWorldTransform(legacyTransform);
        PreviewMesh->SetVisibility(visible);
        return true;
    }
#endif
    Primitive->SetTransform(legacyTransform);
    Primitive->SetVisible(visible);
    return true;
}

bool FLibraCpuRibbonSceneRenderer::GetPresentation(FTransform& transform, FBoxSphereBounds& bounds) const
{
    check(IsInGameThread());
#if WITH_EDITOR
    if (IsValid(PreviewMesh.Get()) && PreviewMesh->IsRegistered())
    {
        transform = PreviewMesh->GetComponentTransform();
        bounds = PreviewMesh->Bounds;
        return true;
    }
#endif
    if (DirectScene && DirectHasFrame)
    {
        if (!RepresentableTransform(DirectTransform, transform))
        {
            UE_LOG(LogTemp, Warning, TEXT("CPU Ribbon direct draw uses an affine matrix that the FTransform snapshot API cannot represent."));
            return false;
        }
        bounds = DirectBounds;
        return true;
    }
    if (!Primitive)
    {
        return false;
    }
    transform = Primitive->WorldTransform;
    bounds = Primitive->WorldBounds;
    return true;
}

void FLibraCpuRibbonSceneRenderer::Remove()
{
    check(IsInGameThread());
    SharedOwner.Reset();
    SharedWorld.Reset();
#if WITH_EDITOR
    if (IsValid(PreviewMesh.Get()))
    {
        PreviewMesh->SetVisibility(false);
        PreviewMesh->DestroyComponent();
    }
    PreviewMesh.Reset();
#endif
    if (DirectScene)
    {
        StopPrivateCpuRibbonScene(DirectScene);
        DirectScene.Reset();
    }
    if (Primitive)
    {
        Primitive->SetVisible(false);
        Primitive->Remove();
    }
}

auto FLibraCpuRibbonSceneRenderer::Discard(liberafx::topology::CpuRibbonCpuConsumer& consumer,
    liberafx::Result& shutdownResult) -> liberafx::Result
{
    check(IsInGameThread());
    Remove();
    return consumer.discardDetachedForTeardown(shutdownResult);
}

FLibraCpuRibbonSpriteConsumer::FLibraCpuRibbonSpriteConsumer(
    std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer> consumer,
    TUniquePtr<FLibraCpuRibbonSceneRenderer> ribbon, TUniquePtr<FLibraSpawnableRenderState> sprite)
    : Consumer(std::move(consumer)), Ribbon(MoveTemp(ribbon)), Sprite(MoveTemp(sprite))
{
}

FLibraCpuRibbonSpriteConsumer::~FLibraCpuRibbonSpriteConsumer()
{
    check(IsInGameThread());
    if (Ribbon)
    {
        Ribbon->Remove();
    }
    if (Sprite)
    {
        Sprite->RetirePrivateSharedCpuSprites();
    }
    if (Consumer)
    {
        auto shutdown = liberafx::Result::NotReady;
        const auto result = Consumer->discardDetachedForTeardown(shutdown);
        if (result != liberafx::Result::Ok || shutdown != liberafx::Result::Ok)
        {
            UE_LOG(LogTemp, Error, TEXT("Shared CPU Ribbon/Sprite retirement failed (%d, %d)."),
                static_cast<int32>(result), static_cast<int32>(shutdown));
        }
    }
}

auto FLibraCpuRibbonSpriteConsumer::Advance(const uint8 systemId[16], double widthScale,
    liberafx::topology::RibbonMode mode, const std::vector<liberafx::topology::RibbonProfileKey>& profileKeys,
    bool waveEnabled, liberafx::topology::RibbonWidthWave wave, const liberafx::DrawCommand& draw,
    const liberafx::topology::CpuRibbonFrameInputs& inputs, double at, double delta,
    const FMatrix& worldTransform, bool visible, bool& retryable) -> liberafx::Result
{
    check(IsInGameThread());
    retryable = false;
    if (Stopped || !Consumer || !Ribbon || !Sprite)
    {
        LastError = TEXT("Shared CPU Ribbon/Sprite owner is unavailable or already stopped.");
        Stop();
        return liberafx::Result::NotReady;
    }
    const auto result = Ribbon->Advance(*Consumer, systemId, widthScale, mode, profileKeys,
        waveEnabled, wave, draw, inputs, at, delta, worldTransform, visible, retryable, Sprite.Get());
    if (retryable && HasFrame &&
        (!Ribbon->SharedBindingCurrent(*Sprite) || Ribbon->HasMaterialFailure() ||
            !Sprite->PrivateSharedCpuSpriteCurrent()))
    {
        retryable = false;
        LastError = TEXT("Shared CPU Ribbon/Sprite material or presentation changed during backpressure.");
        Stop();
        return liberafx::Result::NotReady;
    }
    if (result != liberafx::Result::Ok && !retryable)
    {
        Stopped = true;
        LastError = Ribbon->GetDirectError();
        if (LastError.IsEmpty())
        {
            LastError = TEXT("Shared CPU Ribbon/Sprite frame failed; both draws were retired.");
        }
    }
    if (result == liberafx::Result::Ok)
    {
        HasFrame = true;
    }
    return result;
}

auto FLibraCpuRibbonSpriteConsumer::ValidateCurrent() -> liberafx::Result
{
    check(IsInGameThread());
    if (Stopped || !HasFrame || !Ribbon || !Sprite || !Ribbon->SharedBindingCurrent(*Sprite) ||
        Ribbon->HasMaterialFailure() ||
        !Sprite->PrivateSharedCpuSpriteCurrent())
    {
        LastError = TEXT("Shared CPU Ribbon/Sprite material or presentation was invalidated.");
        Stop();
        return liberafx::Result::NotReady;
    }
    return liberafx::Result::Ok;
}

auto FLibraCpuRibbonSpriteConsumer::Stop(bool force) -> liberafx::Result
{
    check(IsInGameThread());
    Stopped = true;
    HasFrame = false;
    if (Ribbon)
    {
        Ribbon->Remove();
    }
    if (Sprite)
    {
        Sprite->RetirePrivateSharedCpuSprites();
    }
    const auto result = !Consumer ? liberafx::Result::NotReady :
        force ? Consumer->forceTerminate({}) : Consumer->stop();
    if (result != liberafx::Result::Ok)
    {
        if (!LastError.IsEmpty())
        {
            LastError += TEXT(" ");
        }
        LastError += FString::Printf(TEXT("Shared Host %s returned %d."),
            force ? TEXT("force termination") : TEXT("stop"), static_cast<int32>(result));
    }
    return result;
}
