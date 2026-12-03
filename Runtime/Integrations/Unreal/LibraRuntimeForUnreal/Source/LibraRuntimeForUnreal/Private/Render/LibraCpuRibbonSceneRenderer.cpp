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
    const bool validWorld = world &&
        (world->WorldType == EWorldType::PIE || world->WorldType == EWorldType::EditorPreview);
    const bool validBlend = material.GetBlendMode() == BLEND_Translucent ||
        (world && world->WorldType == EWorldType::EditorPreview);
    if (Primitive || DirectScene || PreviewMesh.IsValid() || !actor || !validWorld ||
        vertexCapacity < 0 || vertexCapacity > 1000000 ||
        indexCapacity < 0 || indexCapacity > 3000000 || !validBlend)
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
    auto& uv1s = scratch.Uv1s;
    positions.Reset(vertexCount);
    colors.Reset(vertexCount);
    uvs.Reset(vertexCount);
    uv1s.Reset(vertexCount);
    const auto hasUv1 = slot.VertexParticleIndices.Num() == vertexCount;
    for (auto i = 0; i < vertexCount; ++i)
    {
        const auto& vertex = slot.MaterialVertices[i];
        positions.Emplace(vertex.position[0], vertex.position[1], vertex.position[2]);
        colors.Emplace(vertex.color[0], vertex.color[1], vertex.color[2], vertex.color[3]);
        uvs.Emplace(vertex.uv[0], vertex.uv[1]);
        if (hasUv1)
        {
            uv1s.Emplace(static_cast<double>(slot.VertexParticleIndices[i]), 0.0);
        }
    }
    mesh.SetWorldTransform(transform);
    auto result = EPreviewMeshWrite::Updated;
    if (canUpdate)
    {
        // UE copies the vertex data for its render-thread update, or keeps
        // it in the component when the scene proxy is pending recreation.
        mesh.UpdateMeshSection_LinearColor(0, positions, {}, uvs, uv1s, {}, {}, colors, {}, false);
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
        mesh.CreateMeshSection_LinearColor(0, positions, triangles, {}, uvs, uv1s, {}, {}, colors, {},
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

bool FLibraCpuRibbonSceneRenderer::PublishUnifiedParticles(
    const TArray<liberafx::CpuParticleSnapshot>& particles,
    const FMatrix& worldTransform, const FVector& cameraPosition, bool hasCamera,
    bool visible, double widthScale, uint8 kind, uint8 ribbonMode,
    TMap<uint64, TArray<FVector>>& trailHistory, uint32 trailMaxPoints,
    double trailMinDistance, float drawScale, FString& error,
    const FLibraRibbonUvCurveOptions& uvCurve)
{
    check(IsInGameThread());
    auto* mesh = PreviewMesh.Get();
    if (!IsValid(mesh))
    {
        error = TEXT("Unified CPU Ribbon preview mesh is not initialized.");
        return false;
    }

    auto& slot = Slots[0];
    slot.MaterialVertices.Reset();
    slot.VertexParticleIndices.Reset();
    slot.Indices.Reset();

    const FVector localCamera = hasCamera
        ? worldTransform.InverseTransformPosition(cameraPosition)
        : FVector::ZeroVector;

    const auto appendStripWithSideMode = [&](const TArray<FVector>& rawPoints, const TArray<FLinearColor>& rawColors,
        const TArray<double>& rawHalfWidths, uint32 particleIndex, int32 planeIndex)
    {
        if (rawPoints.Num() < 2)
        {
            return;
        }
        TArray<FVector> smoothPoints;
        TArray<FLinearColor> smoothColors;
        TArray<double> smoothHalfWidths;
        const TArray<FVector>* pointsPtr = &rawPoints;
        const TArray<FLinearColor>* colorsPtr = &rawColors;
        const TArray<double>* widthsPtr = &rawHalfWidths;
        if (uvCurve.CurveEnabled && rawPoints.Num() >= 2)
        {
            const int32 subdiv = FMath::Clamp<int32>(static_cast<int32>(uvCurve.CurveSubdivisions), 1, 16);
            if (subdiv > 1)
            {
                const int32 rawCount = rawPoints.Num();
                const int32 outCount = (rawCount - 1) * subdiv + 1;
                smoothPoints.Reserve(outCount);
                smoothColors.Reserve(outCount);
                smoothHalfWidths.Reserve(outCount);
                for (int32 i = 0; i + 1 < rawCount; ++i)
                {
                    const FVector& p0 = rawPoints[FMath::Max(0, i - 1)];
                    const FVector& p1 = rawPoints[i];
                    const FVector& p2 = rawPoints[i + 1];
                    const FVector& p3 = rawPoints[FMath::Min(rawCount - 1, i + 2)];
                    for (int32 s = 0; s < subdiv; ++s)
                    {
                        const double t = static_cast<double>(s) / static_cast<double>(subdiv);
                        const double t2 = t * t;
                        const double t3 = t2 * t;
                        const FVector pt = 0.5 * ((2.0 * p1) +
                            (-p0 + p2) * t +
                            (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t2 +
                            (-p0 + 3.0 * p1 - 3.0 * p2 + p3) * t3);
                        smoothPoints.Add(pt);
                        smoothColors.Add(FMath::Lerp(rawColors[i], rawColors[i + 1], static_cast<float>(t)));
                        smoothHalfWidths.Add(FMath::Lerp(rawHalfWidths[i], rawHalfWidths[i + 1], t));
                    }
                }
                smoothPoints.Add(rawPoints.Last());
                smoothColors.Add(rawColors.Last());
                smoothHalfWidths.Add(rawHalfWidths.Last());
                pointsPtr = &smoothPoints;
                colorsPtr = &smoothColors;
                widthsPtr = &smoothHalfWidths;
            }
        }
        const TArray<FVector>& points = *pointsPtr;
        const TArray<FLinearColor>& colors = *colorsPtr;
        const TArray<double>& halfWidths = *widthsPtr;
        const uint32 baseVertex = static_cast<uint32>(slot.MaterialVertices.Num());
        const int32 count = points.Num();
        TArray<double> cumDist;
        cumDist.SetNumUninitialized(count);
        cumDist[0] = 0.0;
        for (int32 i = 1; i < count; ++i)
        {
            cumDist[i] = cumDist[i - 1] + FVector::Dist(points[i - 1], points[i]);
        }
        const double totalLen = cumDist[count - 1];
        const double scaleUnits = FMath::Max(1e-4, static_cast<double>(drawScale));
        const double headUvEnd = FMath::Clamp(uvCurve.UvHeadEnd, 0.0, 1.0);
        const double tailUvStart = FMath::Clamp(uvCurve.UvTailStart, headUvEnd, 1.0);
        for (int32 i = 0; i < count; ++i)
        {
            const FVector dir = (i + 1 < count)
                ? (points[i + 1] - points[i]).GetSafeNormal()
                : (points[i] - points[i - 1]).GetSafeNormal();
            FVector side;
            if (planeIndex == 0 && hasCamera && ribbonMode == 0)
            {
                const FVector toCam = (localCamera - points[i]).GetSafeNormal();
                side = FVector::CrossProduct(dir, toCam).GetSafeNormal();
            }
            else
            {
                side = FVector::CrossProduct(dir, FVector::UpVector).GetSafeNormal();
                if (side.IsNearlyZero())
                {
                    side = FVector::CrossProduct(dir, FVector::RightVector).GetSafeNormal();
                    if (side.IsNearlyZero()) side = FVector(1.0, 0.0, 0.0);
                }
                if (planeIndex == 1)
                {
                    side = FVector::CrossProduct(dir, side).GetSafeNormal();
                }
            }
            if (side.IsNearlyZero())
            {
                side = FVector::CrossProduct(dir, FVector::UpVector).GetSafeNormal();
                if (side.IsNearlyZero()) side = FVector(1.0, 0.0, 0.0);
            }
            const double hw = FMath::Max(0.1, halfWidths[i]);
            const FVector p0 = points[i] - side * hw;
            const FVector p1 = points[i] + side * hw;
            const double d = cumDist[i];
            double uCoord = count > 1 ? static_cast<double>(i) / static_cast<double>(count - 1) : 0.0;
            if (uvCurve.UvMode == 0) // Stretch
            {
                if (totalLen > 1e-6) uCoord = d / totalLen;
            }
            else if (uvCurve.UvMode == 1) // Tile (fixed length repeat)
            {
                const double tileLen = FMath::Max(1e-4, uvCurve.UvTileLength * scaleUnits);
                uCoord = d / tileLen;
            }
            else if (uvCurve.UvMode == 2) // 3-Slice (fixed length)
            {
                if (totalLen <= 1e-6)
                {
                    uCoord = 0.0;
                }
                else
                {
                    double effHead = FMath::Max(0.0, uvCurve.UvHeadLength * scaleUnits);
                    double effTail = FMath::Max(0.0, uvCurve.UvTailLength * scaleUnits);
                    if (effHead + effTail > totalLen)
                    {
                        const double s = totalLen / (effHead + effTail);
                        effHead *= s;
                        effTail *= s;
                    }
                    const double midLen = totalLen - effHead - effTail;
                    if (effHead > 1e-6 && d <= effHead)
                        uCoord = (d / effHead) * headUvEnd;
                    else if (effTail > 1e-6 && d >= totalLen - effTail)
                        uCoord = tailUvStart + ((d - (totalLen - effTail)) / effTail) * (1.0 - tailUvStart);
                    else if (midLen > 1e-6)
                        uCoord = headUvEnd + ((d - effHead) / midLen) * (tailUvStart - headUvEnd);
                    else
                        uCoord = headUvEnd;
                }
            }
            else if (uvCurve.UvMode == 3) // 3-Slice (ratio)
            {
                const double t = totalLen > 1e-6 ? (d / totalLen) : uCoord;
                double effHeadR = FMath::Clamp(uvCurve.UvHeadLength, 0.0, 1.0);
                double effTailR = FMath::Clamp(uvCurve.UvTailLength, 0.0, 1.0);
                if (effHeadR + effTailR > 1.0)
                {
                    const double s = 1.0 / (effHeadR + effTailR);
                    effHeadR *= s;
                    effTailR *= s;
                }
                const double midR = 1.0 - effHeadR - effTailR;
                if (effHeadR > 1e-6 && t <= effHeadR)
                    uCoord = (t / effHeadR) * headUvEnd;
                else if (effTailR > 1e-6 && t >= 1.0 - effTailR)
                    uCoord = tailUvStart + ((t - (1.0 - effTailR)) / effTailR) * (1.0 - tailUvStart);
                else if (midR > 1e-6)
                    uCoord = headUvEnd + ((t - effHeadR) / midR) * (tailUvStart - headUvEnd);
                else
                    uCoord = headUvEnd;
            }
            const float u = static_cast<float>(uCoord);
            const FLinearColor& c = colors[i];

            liberafx::RenderVertex v0{};
            v0.position[0] = static_cast<float>(p0.X); v0.position[1] = static_cast<float>(p0.Y); v0.position[2] = static_cast<float>(p0.Z);
            v0.color[0] = c.R; v0.color[1] = c.G; v0.color[2] = c.B; v0.color[3] = c.A;
            v0.uv[0] = u; v0.uv[1] = 0.0f;

            liberafx::RenderVertex v1 = v0;
            v1.position[0] = static_cast<float>(p1.X); v1.position[1] = static_cast<float>(p1.Y); v1.position[2] = static_cast<float>(p1.Z);
            v1.uv[1] = 1.0f;

            slot.MaterialVertices.Add(v0);
            slot.MaterialVertices.Add(v1);
            slot.VertexParticleIndices.Add(particleIndex);
            slot.VertexParticleIndices.Add(particleIndex);
        }
        for (int32 i = 0; i + 1 < count; ++i)
        {
            const uint32 i0 = baseVertex + static_cast<uint32>(i * 2);
            const uint32 i1 = i0 + 1;
            const uint32 i2 = i0 + 2;
            const uint32 i3 = i0 + 3;
            slot.Indices.Add(i0); slot.Indices.Add(i1); slot.Indices.Add(i2);
            slot.Indices.Add(i2); slot.Indices.Add(i1); slot.Indices.Add(i3);
        }
    };

    const auto appendStrip = [&](const TArray<FVector>& points, const TArray<FLinearColor>& colors,
        const TArray<double>& halfWidths, uint32 particleIndex)
    {
        appendStripWithSideMode(points, colors, halfWidths, particleIndex, 0);
        if (ribbonMode == 1)
        {
            appendStripWithSideMode(points, colors, halfWidths, particleIndex, 1);
        }
    };

    if (kind == 1) // Trail
    {
        const int32 maxPts = FMath::Clamp<int32>(static_cast<int32>(trailMaxPoints > 0 ? trailMaxPoints : 8), 2, 4096);
        const double minDist = FMath::Max(0.01, trailMinDistance);
        TSet<uint64> liveIds;
        liveIds.Reserve(particles.Num());
        for (int32 i = 0; i < particles.Num(); ++i)
        {
            const auto& p = particles[i];
            if (p.id == 0) continue;
            liveIds.Add(p.id);
            const FVector pos(p.position[0] * drawScale, p.position[1] * drawScale, p.position[2] * drawScale);
            auto& pts = trailHistory.FindOrAdd(p.id);
            if (pts.IsEmpty() || FVector::Dist(pts.Last(), pos) >= minDist)
            {
                pts.Add(pos);
                if (pts.Num() > maxPts)
                {
                    pts.RemoveAt(0, pts.Num() - maxPts);
                }
            }
            if (pts.Num() >= 2)
            {
                TArray<FLinearColor> cols;
                TArray<double> hws;
                cols.Init(FLinearColor(p.color[0], p.color[1], p.color[2], p.color[3]), pts.Num());
                hws.Init(0.5 * FMath::Max(0.1, static_cast<double>(p.size[0])) * drawScale * widthScale, pts.Num());
                appendStrip(pts, cols, hws, static_cast<uint32>(i));
            }
        }
        for (auto it = trailHistory.CreateIterator(); it; ++it)
        {
            if (!liveIds.Contains(it.Key())) it.RemoveCurrent();
        }
    }
    else // Chain / Spatial / ShortestPath / NeighborPropagation
    {
        TArray<FVector> pts;
        TArray<FLinearColor> cols;
        TArray<double> hws;
        pts.Reserve(particles.Num());
        cols.Reserve(particles.Num());
        hws.Reserve(particles.Num());
        for (const auto& p : particles)
        {
            if (p.id == 0) continue;
            pts.Emplace(p.position[0] * drawScale, p.position[1] * drawScale, p.position[2] * drawScale);
            cols.Emplace(p.color[0], p.color[1], p.color[2], p.color[3]);
            hws.Add(0.5 * FMath::Max(0.1, static_cast<double>(p.size[0])) * drawScale * widthScale);
        }
        appendStrip(pts, cols, hws, 0);
    }

    const auto writeResult = UpdateMaterialPreviewMesh(*mesh, slot, FTransform(worldTransform), visible, PreviewScratch);
    return writeResult != EPreviewMeshWrite::Rejected;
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
    slot.VertexParticleIndices.Reset();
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
    FLibraSpawnableRenderState* sharedSprite, const liberafx::SpawnableScope* forceScope) -> liberafx::Result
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
    int32 selected = INDEX_NONE;
    for (auto attempt = 0; attempt < UE_ARRAY_COUNT(Slots); ++attempt)
    {
        const auto index = (NextSlot + attempt) % UE_ARRAY_COUNT(Slots);
        if (Slots[index].UploadFence.IsFenceComplete())
        {
            selected = static_cast<int32>(index);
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
    // Child Force uses the shared Core boundary frame (no time advance); the
    // rest of this frame (prepare, shared Sprite, publish) is unchanged.
    result = forceScope ? consumer.forceScopeReserved(ticket, *forceScope)
                        : consumer.advanceReserved(ticket, at, delta, inputs);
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
        const auto staleTarget = forceScope &&
            (result == liberafx::Result::InvalidHandle || result == liberafx::Result::InvalidArgument);
        retryable = (result == liberafx::Result::Busy || staleTarget) && abandoned == liberafx::Result::Ok;
        if (staleTarget && retryable)
        {
            DirectError = TEXT("The child instance to force-terminate no longer exists; playback continues.");
        }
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
        if (particles.IsEmpty())
        {
            DirectError = TEXT("Shared CPU Sprite has no prepared particle capacity.");
            return liberafx::Result::InvalidHandle;
        }
        const auto capacity = static_cast<std::size_t>(particles.Num());
        auto particleCount = std::size_t{};
        auto required = std::size_t{};
        auto stamp = liberafx::topology::CpuRibbonCpuStamp{};
        auto time = liberafx::EffectTimeSnapshot{};
        result = consumer.copyPreparedParticles(ticket, particles.GetData(), capacity,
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
            // The capacity covers every live and retiring scope at the owner
            // particle limit; overflow still stops both draws visibly.
            DirectError = result == liberafx::Result::InsufficientWork
                ? FString::Printf(TEXT("Shared CPU Sprite needs %llu particles in one frame (all instances together); the limit is %llu. Lower capacity or Max Active Per Template."),
                    static_cast<unsigned long long>(required), static_cast<unsigned long long>(capacity))
                : TEXT("CPU Ribbon and Sprite could not stage the same particle epoch.");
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
        if (!sharedSprite->StagePrivateSharedCpuSprite(time.effectTime, particles.GetData(), particleCount,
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

auto FLibraCpuRibbonSceneRenderer::AdvanceEffect(liberafx::topology::CpuRibbonCpuConsumer& consumer,
    TArrayView<FLibraCpuRibbonEffectDraw> draws, const liberafx::topology::CpuRibbonFrameInputs& inputs,
    double at, double delta, const FMatrix& worldTransform, bool visible, bool& retryable,
    FString& error, const FLibraCpuRibbonMixedFrameHooks* mixed,
    const liberafx::SpawnableScope* forceScope) -> liberafx::Result
{
    check(IsInGameThread());
    retryable = false;
    error.Reset();
    auto accepted = false;
    if (mixed && (!mixed->Stage || !mixed->Issue))
    {
        error = TEXT("Mixed CPU + GPU Ribbon frame hooks are incomplete.");
        return liberafx::Result::InvalidArgument;
    }
    const auto retireAll = [&]() {
        for (auto& entry : draws)
        {
            if (entry.Scene)
            {
                entry.Scene->Remove();
            }
            if (entry.SharedSprite)
            {
                entry.SharedSprite->RetirePrivateSharedCpuSprites();
            }
        }
        consumer.closeFrameAdmission();
    };
    ON_SCOPE_EXIT {
        if (!accepted && !retryable)
        {
            retireAll();
        }
    };
    if (draws.IsEmpty() || draws.Num() > static_cast<int32>(liberafx::topology::cpuRibbonCpuMaxFrameSystems) ||
        !IsSupportedDirectTransform(worldTransform))
    {
        error = TEXT("CPU Ribbon effect frame is invalid.");
        return liberafx::Result::InvalidArgument;
    }
    // Presentation: every entry is a direct cooked scene, or (editor only)
    // every entry is the explicit PIE material preview mesh. Never mixed, and
    // the PIE preview never carries the GPU half of an LFRD 19 effect.
    const auto isPreview = [](const FLibraCpuRibbonSceneRenderer* scene) {
        auto preview = false;
#if WITH_EDITOR
        preview = scene && !scene->DirectScene && IsValid(scene->PreviewMesh.Get()) &&
            scene->PreviewMesh->IsRegistered();
#endif
        return preview;
    };
    const auto preview = isPreview(draws[0].Scene);
    auto legacyTransform = FTransform{};
    if (preview && (mixed || !RepresentableTransform(worldTransform, legacyTransform)))
    {
        error = mixed
            ? TEXT("The PIE material preview does not support a mixed CPU + GPU Ribbon effect.")
            : TEXT("CPU Ribbon material preview does not support a sheared transform.");
        return liberafx::Result::InvalidArgument;
    }
    const auto identity = liberafx::DrawCommand{};
    for (auto index = 0; index < draws.Num(); ++index)
    {
        const auto& entry = draws[index];
        const auto* scene = entry.Scene;
        const auto& draw = entry.Draw;
        auto invalid = !scene || (preview ? !isPreview(scene) : !scene->DirectScene) ||
            scene->HasMaterialFailure() || !entry.SystemId ||
            !entry.ProfileKeys ||
            (entry.SharedSprite && !scene->SharedBindingCurrent(*entry.SharedSprite)) ||
            (entry.SharedSprite && !entry.SharedSprite->PrivateCpuSpriteMaterialCurrent()) ||
            !FMath::IsFinite(entry.WidthScale) || entry.WidthScale < 0 || entry.WidthScale > 10000 ||
            (entry.Mode != liberafx::topology::RibbonMode::Single && entry.Mode != liberafx::topology::RibbonMode::Cross) ||
            (entry.WaveEnabled && (entry.ProfileKeys->empty() ||
                liberafx::topology::validateRibbonWidthWave(entry.Wave) != liberafx::Result::Ok)) ||
            draw.material.value == 0 || draw.texture.value != 0 || draw.geometry.value != 0 ||
            draw.blend != liberafx::BlendMode::Alpha || !draw.depthTest || draw.depthWrite || draw.sortKey != 0;
        for (auto other = 0; other < index && !invalid; ++other)
        {
            invalid = draws[other].Scene == scene ||
                (entry.SharedSprite && draws[other].SharedSprite == entry.SharedSprite) ||
                FMemory::Memcmp(draws[other].SystemId, entry.SystemId, 16) == 0;
        }
        for (auto value = 0u; value < UE_ARRAY_COUNT(draw.transform) && !invalid; ++value)
        {
            invalid = draw.transform[value] != identity.transform[value];
        }
        for (auto value : draw.tint)
        {
            invalid = invalid || value != 1;
        }
        if (invalid)
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d draw is invalid; playback stopped."), index);
            return liberafx::Result::InvalidArgument;
        }
    }
    // Every entry advances on the same Core slot index, so each scene's slot
    // with that index must have retired its previous upload.
    int32 selected = INDEX_NONE;
    for (auto attempt = 0; attempt < UE_ARRAY_COUNT(draws[0].Scene->Slots); ++attempt)
    {
        const auto index = (draws[0].Scene->NextSlot + attempt) % UE_ARRAY_COUNT(draws[0].Scene->Slots);
        auto ready = true;
        for (const auto& entry : draws)
        {
            ready = ready && entry.Scene->Slots[index].UploadFence.IsFenceComplete();
        }
        if (ready)
        {
            selected = static_cast<int32>(index);
            break;
        }
    }
    if (selected == INDEX_NONE)
    {
        retryable = true;
        return liberafx::Result::Busy;
    }
    for (auto& entry : draws)
    {
        entry.Scene->Slots[selected].Indices.Reserve(entry.Scene->Slots[selected].IndexCapacity);
    }
    auto ticket = std::uint64_t{};
    auto result = consumer.reserveDetachedCopy(selected, ticket);
    if (result != liberafx::Result::Ok)
    {
        retryable = result == liberafx::Result::Busy;
        return result;
    }
    result = forceScope ? consumer.forceScopeReserved(ticket, *forceScope)
                        : consumer.advanceReserved(ticket, at, delta, inputs);
    if (result != liberafx::Result::Ok)
    {
        // Only a still-Reserved ticket can be abandoned; a Host failure has
        // already closed admission, so that stays fatal for every entry.
        const auto abandoned = consumer.abandonFrame(ticket);
        const auto staleTarget = forceScope &&
            (result == liberafx::Result::InvalidHandle || result == liberafx::Result::InvalidArgument);
        retryable = (result == liberafx::Result::Busy || staleTarget) && abandoned == liberafx::Result::Ok;
        if (staleTarget && retryable)
        {
            error = TEXT("The child instance to force-terminate no longer exists; playback continues.");
        }
        return result;
    }
    const auto options = LibraFlexiblePlaneOptions{0, 0, 0, 1, 0, 0, 0, 0, 1};
    auto profiles = std::array<liberafx::topology::RibbonProfile, liberafx::topology::cpuRibbonCpuMaxFrameSystems>{};
    auto systems = std::array<liberafx::topology::CpuRibbonCpuSystemFrame, liberafx::topology::cpuRibbonCpuMaxFrameSystems>{};
    for (auto index = 0; index < draws.Num(); ++index)
    {
        auto& entry = draws[index];
        auto& system = systems[index];
        system.systemId = entry.SystemId;
        system.width = entry.WidthScale;
        system.options = options;
        system.mode = entry.Mode;
        system.draw = entry.Draw;
        system.copy = Copy;
        system.context = &entry.Scene->Slots[selected];
        if (!entry.ProfileKeys->empty())
        {
            profiles[index] = liberafx::topology::RibbonProfile{entry.ProfileKeys->data(), entry.ProfileKeys->size()};
            system.profile = &profiles[index];
            system.sampling = liberafx::topology::internal::cpuRibbonProfileSampling;
            system.wave = entry.WaveEnabled ? &entry.Wave : nullptr;
        }
    }
    result = consumer.prepareFrameSystems(ticket, systems.data(), static_cast<std::size_t>(draws.Num()));
    if (result != liberafx::Result::Ok)
    {
        error = result == liberafx::Result::InsufficientWork
            ? TEXT("A CPU Ribbon effect entry exceeded a fixed geometry or topology capacity; every entry stopped.")
            : TEXT("CPU Ribbon effect geometry failed; every entry stopped without a substitute.");
        return result;
    }
    for (auto index = 0; index < draws.Num(); ++index)
    {
        auto& entry = draws[index];
        if (!entry.SharedSprite && !entry.HasProceduralMaterial)
        {
            continue;
        }
        auto& slot = entry.Scene->Slots[selected];
        auto& particles = entry.Scene->SharedParticles;
        if (particles.IsEmpty())
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d shared Sprite has no particle capacity."), index);
            return liberafx::Result::InvalidHandle;
        }
        const auto capacity = static_cast<std::size_t>(particles.Num());
        auto particleCount = std::size_t{};
        auto required = std::size_t{};
        auto stamp = liberafx::topology::CpuRibbonCpuStamp{};
        auto time = liberafx::EffectTimeSnapshot{};
        result = consumer.copyPreparedSystemParticles(ticket, static_cast<std::size_t>(index), particles.GetData(),
            capacity, particleCount, required, stamp, &time);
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
            error = result == liberafx::Result::InsufficientWork
                ? FString::Printf(TEXT("CPU Ribbon effect entry %d shared Sprite needs %llu particles; the limit is %llu. Every entry stopped."),
                    index, static_cast<unsigned long long>(required), static_cast<unsigned long long>(capacity))
                : FString::Printf(TEXT("CPU Ribbon effect entry %d Ribbon and Sprite could not stage the same particle epoch."), index);
            return result == liberafx::Result::Ok ? liberafx::Result::InvalidHandle : result;
        }
        if (entry.HasProceduralMaterial)
        {
            const auto vertCount = slot.MaterialVertices.Num();
            slot.VertexParticleIndices.SetNumUninitialized(vertCount);
            if (particleCount > 0)
            {
                for (auto v = 0; v < vertCount; ++v)
                {
                    const auto& mv = slot.MaterialVertices[v];
                    auto bestIdx = uint32{0};
                    auto bestDistSq = std::numeric_limits<double>::max();
                    for (auto p = std::size_t{}; p < particleCount; ++p)
                    {
                        const auto dx = static_cast<double>(mv.position[0]) - particles[p].position[0];
                        const auto dy = static_cast<double>(mv.position[1]) - particles[p].position[1];
                        const auto dz = static_cast<double>(mv.position[2]) - particles[p].position[2];
                        const auto d2 = dx * dx + dy * dy + dz * dz;
                        if (d2 < bestDistSq)
                        {
                            bestDistSq = d2;
                            bestIdx = static_cast<uint32>(p);
                        }
                    }
                    slot.VertexParticleIndices[v] = bestIdx;
                }
            }
            else
            {
                FMemory::Memzero(slot.VertexParticleIndices.GetData(),
                    static_cast<SIZE_T>(vertCount) * sizeof(uint32));
            }
            if (entry.OnProceduralParticles)
            {
                entry.OnProceduralParticles(MakeArrayView(particles.GetData(), static_cast<int32>(particleCount)));
            }
        }
        if (entry.SharedSprite)
        {
            auto words = std::array<uint32, 4>{};
            for (auto word = 0; word < 4; ++word)
            {
                for (auto byte = 0; byte < 4; ++byte)
                {
                    words[word] = (words[word] << 8) | entry.SystemId[word * 4 + byte];
                }
            }
            if (!entry.SharedSprite->StagePrivateSharedCpuSprite(time.effectTime, particles.GetData(), particleCount,
                FGuid(words[0], words[1], words[2], words[3]), worldTransform, visible))
            {
                error = FString::Printf(TEXT("CPU Ribbon effect entry %d shared Sprite staging failed; every entry stopped."), index);
                return liberafx::Result::NotReady;
            }
        }
    }
    for (const auto& entry : draws)
    {
        if (!preview && entry.Scene->DirectSerial == (std::numeric_limits<uint64>::max)())
        {
            error = TEXT("CPU Ribbon effect presentation serial exhausted.");
            return liberafx::Result::CounterOverflow;
        }
    }
    // Core's ticket finishes once for the whole effect; only then are the
    // engine copies made visible. A rejected submission stops every entry.
    result = consumer.publishDetachedCopy(ticket);
    if (result != liberafx::Result::Ok)
    {
        error = TEXT("CPU Ribbon effect frame could not be published.");
        return result;
    }
    // Mixed: lifecycle and every GPU input are staged against the same Host
    // boundary before the first CPU scene becomes visible.
    if (mixed && !mixed->Stage(error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Mixed effect GPU frame could not be staged; every CPU and GPU draw stopped.");
        }
        return liberafx::Result::NotReady;
    }
#if WITH_EDITOR
    if (preview)
    {
        // Same ticket, slot and validation as the direct scenes; only the UE
        // preview mesh (which copies the data) presents each entry.
        for (auto index = 0; index < draws.Num(); ++index)
        {
            auto& scene = *draws[index].Scene;
            if (UpdateMaterialPreviewMesh(*scene.PreviewMesh, scene.Slots[selected], legacyTransform, visible,
                    scene.PreviewScratch) == EPreviewMeshWrite::Rejected)
            {
                error = FString::Printf(TEXT("CPU Ribbon effect entry %d material preview geometry is invalid; every entry stopped."), index);
                return liberafx::Result::InvalidArgument;
            }
            scene.NextSlot = (selected + 1) % UE_ARRAY_COUNT(scene.Slots);
        }
    }
#endif
    for (auto index = 0; index < draws.Num() && !preview; ++index)
    {
        auto& scene = *draws[index].Scene;
        auto& slot = scene.Slots[selected];
        if (!SubmitPrivateCpuRibbonScene(scene.DirectScene, slot.DirectVertices, slot.Indices, worldTransform,
                visible, scene.DirectSerial + 1, scene.DirectError))
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d scene submission failed: %s"), index, *scene.DirectError);
            return liberafx::Result::NotReady;
        }
        ++scene.DirectSerial;
        scene.DirectTransform = worldTransform;
        scene.DirectVisible = visible;
        scene.DirectHasFrame = true;
        scene.DirectLocalBounds = slot.DirectBounds.IsValid
            ? FBoxSphereBounds(slot.DirectBounds) : FBoxSphereBounds(ForceInit);
        scene.DirectBounds = scene.DirectLocalBounds.TransformBy(worldTransform);
        scene.NextSlot = (selected + 1) % UE_ARRAY_COUNT(scene.Slots);
    }
    for (auto index = 0; index < draws.Num(); ++index)
    {
        if (draws[index].SharedSprite && !draws[index].SharedSprite->PublishPrivateSharedCpuSprite())
        {
            error = FString::Printf(TEXT("CPU Ribbon effect entry %d shared Sprite publication failed; every entry stopped."), index);
            return liberafx::Result::NotReady;
        }
    }
    if (mixed && !mixed->Issue(error))
    {
        if (error.IsEmpty())
        {
            error = TEXT("Mixed effect GPU frame could not be issued; every CPU and GPU draw stopped.");
        }
        return liberafx::Result::NotReady;
    }
    accepted = true;
    return liberafx::Result::Ok;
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
        hasScene = SharedWorld.IsValid() &&
            (SharedWorld->WorldType == EWorldType::PIE || SharedWorld->WorldType == EWorldType::EditorPreview) &&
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

bool FLibraCpuRibbonSceneRenderer::ReserveSharedParticles(SIZE_T capacity)
{
    check(IsInGameThread());
    if (capacity == 0 || capacity > static_cast<SIZE_T>(MAX_int32) || !SharedParticles.IsEmpty())
    {
        return false;
    }
    SharedParticles.SetNumUninitialized(static_cast<int32>(capacity));
    return true;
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
