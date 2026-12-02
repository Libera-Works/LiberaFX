#if WITH_DEV_AUTOMATION_TESTS

#include "LibraCpuRibbonSceneRenderer.h"
#include "Misc/AutomationTest.h"
#if WITH_EDITOR
#include "ProceduralMeshComponent.h"
#endif
#include <array>
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuRibbonSceneCopyTest,
    "Libra.Runtime.Rendering.CpuRibbonSceneCopy",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraCpuRibbonSceneCopyTest::RunTest(const FString&)
{
    auto matrix = FMatrix::Identity;
    matrix.M[0][1] = 0.25;
    matrix.M[2][2] = -1;
    TestTrue(TEXT("Direct presentation accepts affine shear and reflection without TRS decomposition"),
        FLibraCpuRibbonSceneRenderer::IsSupportedDirectTransform(matrix));
    matrix.M[0][3] = 1;
    TestFalse(TEXT("Direct presentation rejects non-affine matrices"),
        FLibraCpuRibbonSceneRenderer::IsSupportedDirectTransform(matrix));
    matrix = FMatrix::Identity;
    matrix.M[1][1] = 0;
    TestFalse(TEXT("Direct presentation rejects singular matrices"),
        FLibraCpuRibbonSceneRenderer::IsSupportedDirectTransform(matrix));
    matrix = FMatrix::Identity;
    matrix.M[0][0] = (std::numeric_limits<double>::quiet_NaN)();
    TestFalse(TEXT("Direct presentation rejects non-finite matrices"),
        FLibraCpuRibbonSceneRenderer::IsSupportedDirectTransform(matrix));
    auto renderer = FLibraCpuRibbonSceneRenderer{};
    renderer.MaterialFailure = std::make_shared<std::atomic<bool>>(false);
    TestFalse(TEXT("Material failure initially clear"), renderer.HasMaterialFailure());
    renderer.MaterialFailure->store(true, std::memory_order_release);
    TestTrue(TEXT("Render-thread material failure reaches the owner"), renderer.HasMaterialFailure());
    auto slot = FLibraCpuRibbonSceneRenderer::FSlot{};
    slot.VertexCapacity = 8;
    slot.IndexCapacity = 12;
    slot.Vertices.Reserve(slot.VertexCapacity);
    slot.MaterialVertices.Reserve(slot.VertexCapacity);
    slot.Indices.Reserve(slot.IndexCapacity);
    auto vertices = std::array<liberafx::RenderVertex, 8>{};
    for (auto index = 0u; index < vertices.size(); ++index)
    {
        vertices[index].position[0] = static_cast<float>(index / 2);
        vertices[index].position[1] = static_cast<float>(index % 2);
        vertices[index].uv[0] = static_cast<float>(index / 2);
        vertices[index].uv[1] = static_cast<float>(index % 2);
    }
    vertices[0].color[0] = 0.123456f;
    vertices[0].color[3] = 0.75f;
    vertices[0].uv[0] = 0.125f;
    auto indices = std::array<std::uint32_t, 12>{0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7};
    auto command = liberafx::DrawCommand{};
    command.primitive = liberafx::Primitive::Triangles;
    command.vertices = vertices.data();
    command.vertexCount = vertices.size();
    command.indices = indices.data();
    command.indexCount = indices.size();
    auto stamp = liberafx::topology::CpuRibbonCpuStamp{};
    stamp.epoch = 1;
    stamp.geometryRevision = 1;
    stamp.copySerial = 1;
    const auto batch = liberafx::RenderBatch{&command, 1};
    if (!TestTrue(TEXT("Copies disconnected strips into independent UE arrays"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, batch)))
    {
        return false;
    }
    TestEqual(TEXT("All strip vertices copied"), slot.Vertices.Num(), 8);
    TestEqual(TEXT("All strip indices copied"), slot.Indices.Num(), 12);
    TestEqual(TEXT("Staged geometry retains its epoch"), slot.Stamp.epoch, stamp.epoch);
    TestEqual(TEXT("Staged geometry retains its revision"), slot.Stamp.geometryRevision, stamp.geometryRevision);
    TestEqual(TEXT("Staged geometry retains its copy serial"), slot.Stamp.copySerial, stamp.copySerial);
    vertices[0].position[0] = 100;
    indices[0] = 7;
    TestEqual(TEXT("Vertex copy does not borrow Core"), slot.Vertices[0].Position.X, 0.0f);
    TestEqual(TEXT("Index copy does not borrow Core"), slot.Indices[0], uint32{0});
    TestEqual(TEXT("Material packet does not borrow Core"), slot.MaterialVertices[0].position[0], 0.0f);
    TestEqual(TEXT("Direct material packet keeps linear RGBA without 8-bit quantization"),
        slot.MaterialVertices[0].color[0], 0.123456f);
    TestEqual(TEXT("Direct material packet keeps alpha"), slot.MaterialVertices[0].color[3], 0.75f);
    TestEqual(TEXT("Direct material packet keeps UV0"), slot.MaterialVertices[0].uv[0], 0.125f);
#if WITH_EDITOR
    using EPreviewWrite = FLibraCpuRibbonSceneRenderer::EPreviewMeshWrite;
    auto* mesh = NewObject<UProceduralMeshComponent>(GetTransientPackage());
    if (!TestNotNull(TEXT("Transient UE mesh for authored-material preview"), mesh))
    {
        return false;
    }
    TestTrue(TEXT("First material preview frame builds the UE mesh"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    auto* section = mesh->GetProcMeshSection(0);
    if (!TestNotNull(TEXT("UE mesh owns the preview section"), section))
    {
        return false;
    }
    TestEqual(TEXT("UE mesh owns all copied vertices"), section->ProcVertexBuffer.Num(), 8);
    TestEqual(TEXT("UE mesh owns both strips"), section->ProcIndexBuffer.Num(), 12);
    TestEqual(TEXT("UE mesh preserves UV0"), section->ProcVertexBuffer[0].UV0.X, 0.125);
    TestTrue(TEXT("UE mesh uses linear 8-bit color without sRGB conversion"),
        section->ProcVertexBuffer[0].Color == FLinearColor(0.123456f, 1, 1, 0.75f).ToFColor(false));
    slot.MaterialVertices[0].position[0] = 50;
    TestEqual(TEXT("UE section does not borrow the copied slot"),
        section->ProcVertexBuffer[0].Position.X, 0.0);
    slot.MaterialVertices[0].uv[0] = 0.75f;
    slot.MaterialVertices[0].color[0] = 0.5f;
    slot.MaterialVertices[0].color[3] = 0.25f;
    TestTrue(TEXT("Matching topology updates vertices without rebuilding"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Updated);
    section = mesh->GetProcMeshSection(0);
    TestEqual(TEXT("Vertex update changes position"), section->ProcVertexBuffer[0].Position.X, 50.0);
    TestEqual(TEXT("Vertex update changes UV0"), section->ProcVertexBuffer[0].UV0.X, 0.75);
    TestTrue(TEXT("Vertex update changes linear color and alpha without sRGB conversion"),
        section->ProcVertexBuffer[0].Color == FLinearColor(0.5f, 1, 1, 0.25f).ToFColor(false));
    slot.MaterialVertices[0].position[0] = 0;
    slot.MaterialVertices[0].uv[0] = 0.125f;
    slot.MaterialVertices[0].color[0] = 0.123456f;
    slot.MaterialVertices[0].color[3] = 0.75f;
    slot.Indices[0] = 1;
    slot.Indices[1] = 0;
    TestTrue(TEXT("Different indices with equal counts rebuild the mesh"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    section = mesh->GetProcMeshSection(0);
    TestEqual(TEXT("Rebuilt section uses the new index order"), section->ProcIndexBuffer[0], uint32{1});
    slot.Indices[0] = 0;
    slot.Indices[1] = 1;
    TestTrue(TEXT("Restoring indices rebuilds again"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    section = mesh->GetProcMeshSection(0);
    section->ProcVertexBuffer[0].UV1 = FVector2D(0.5, 0.5);
    TestTrue(TEXT("Unexpected unauthored attributes require a rebuild"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    section = mesh->GetProcMeshSection(0);
    TestTrue(TEXT("Rebuild restores default unused UVs"), section->ProcVertexBuffer[0].UV1 == FVector2D::ZeroVector);
    section->bSectionVisible = false;
    TestTrue(TEXT("Unexpected section flags require a rebuild"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    section = mesh->GetProcMeshSection(0);
    TestTrue(TEXT("Rebuild restores section visibility"), section->bSectionVisible);
    auto savedVertices = slot.MaterialVertices;
    auto savedIndices = slot.Indices;
    slot.Indices.SetNum(6);
    TestTrue(TEXT("A changed index count rebuilds even with the same vertex count"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    section = mesh->GetProcMeshSection(0);
    TestEqual(TEXT("Rebuilt index count"), section->ProcIndexBuffer.Num(), 6);
    slot.Indices = savedIndices;
    TestTrue(TEXT("Restoring the index count rebuilds"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    slot.MaterialVertices.SetNum(4);
    slot.Indices.SetNum(6);
    TestTrue(TEXT("A changed vertex count rebuilds the mesh"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    section = mesh->GetProcMeshSection(0);
    TestEqual(TEXT("Rebuilt vertex count"), section->ProcVertexBuffer.Num(), 4);
    slot.MaterialVertices = MoveTemp(savedVertices);
    slot.Indices = MoveTemp(savedIndices);
    TestTrue(TEXT("Restored geometry rebuilds after topology change"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    section = mesh->GetProcMeshSection(0);
    slot.Indices[0] = 99;
    TestTrue(TEXT("Invalid indices fail rather than being clamped by UE"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rejected);
    TestEqual(TEXT("Rejected update does not replace the section"), section->ProcIndexBuffer[0], uint32{0});
    slot.Indices[0] = 0;
    slot.Indices[1] = 0;
    TestTrue(TEXT("Degenerate index triples fail instead of being silently dropped"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rejected);
    TestEqual(TEXT("Rejected degenerate triangle keeps the old topology"), section->ProcIndexBuffer[1], uint32{1});
    slot.Indices[1] = 1;
    auto empty = FLibraCpuRibbonSceneRenderer::FSlot{};
    TestTrue(TEXT("Empty frame clears the UE section"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, empty, FTransform::Identity, false) ==
            EPreviewWrite::Empty);
    section = mesh->GetProcMeshSection(0);
    TestTrue(TEXT("No stale triangles remain"), !section || section->ProcIndexBuffer.IsEmpty());
    TestFalse(TEXT("Empty hidden frame hides the UE mesh"), mesh->IsVisible());
    TestTrue(TEXT("Repeated empty frame remains empty"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, empty, FTransform::Identity, false) ==
            EPreviewWrite::Empty);
    TestTrue(TEXT("Geometry after empty rebuilds the section"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    mesh->ClearAllMeshSections();
    TestTrue(TEXT("Externally removed section is rebuilt without cached topology"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*mesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);
    auto* restartedMesh = NewObject<UProceduralMeshComponent>(GetTransientPackage());
    if (!TestNotNull(TEXT("Independent mesh after restart"), restartedMesh))
    {
        return false;
    }
    TestTrue(TEXT("New mesh does not reuse a previous section"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*restartedMesh, slot, FTransform::Identity, true) ==
            EPreviewWrite::Rebuilt);

    // Per-frame scratch reuse: identical results to the allocating overload,
    // capacity (not content) survives, and the merged index pass still
    // rejects every range or degeneracy failure without touching the section.
    auto scratch = FLibraCpuRibbonSceneRenderer::FPreviewScratch{};
    auto* scratchMesh = NewObject<UProceduralMeshComponent>(GetTransientPackage());
    if (!TestNotNull(TEXT("Mesh for reused preview scratch"), scratchMesh))
    {
        return false;
    }
    TestTrue(TEXT("Scratch overload builds the first frame"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*scratchMesh, slot, FTransform::Identity, true,
            scratch) == EPreviewWrite::Rebuilt);
    const auto* scratchPositions = scratch.Positions.GetData();
    const auto* scratchColors = scratch.Colors.GetData();
    const auto* scratchUvs = scratch.Uvs.GetData();
    TestTrue(TEXT("Scratch overload updates matching topology"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*scratchMesh, slot, FTransform::Identity, true,
            scratch) == EPreviewWrite::Updated);
    TestTrue(TEXT("Matching frames reuse the scratch storage"),
        scratch.Positions.GetData() == scratchPositions && scratch.Colors.GetData() == scratchColors &&
        scratch.Uvs.GetData() == scratchUvs);
    TestEqual(TEXT("Scratch holds only the current frame"), scratch.Positions.Num(), slot.MaterialVertices.Num());
    auto* scratchSection = scratchMesh->GetProcMeshSection(0);
    auto* referenceSection = restartedMesh->GetProcMeshSection(0);
    if (TestNotNull(TEXT("Scratch mesh section"), scratchSection) &&
        TestNotNull(TEXT("Reference mesh section"), referenceSection) &&
        TestEqual(TEXT("Scratch and allocating overloads write equal vertex counts"),
            scratchSection->ProcVertexBuffer.Num(), referenceSection->ProcVertexBuffer.Num()))
    {
        TestTrue(TEXT("Scratch and allocating overloads write equal indices"),
            scratchSection->ProcIndexBuffer == referenceSection->ProcIndexBuffer);
        for (auto index = 0; index < scratchSection->ProcVertexBuffer.Num(); ++index)
        {
            const auto& written = scratchSection->ProcVertexBuffer[index];
            const auto& expected = referenceSection->ProcVertexBuffer[index];
            TestTrue(TEXT("Scratch and allocating overloads write equal vertices"),
                written.Position == expected.Position && written.Color == expected.Color &&
                written.UV0 == expected.UV0);
        }
    }
    slot.Indices[2] = 99;
    TestTrue(TEXT("Merged pass rejects a range failure in the third corner"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*scratchMesh, slot, FTransform::Identity, true,
            scratch) == EPreviewWrite::Rejected);
    slot.Indices[2] = 1;
    TestTrue(TEXT("Merged pass rejects second/third corner degeneracy"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*scratchMesh, slot, FTransform::Identity, true,
            scratch) == EPreviewWrite::Rejected);
    slot.Indices[2] = 2;
    scratchSection = scratchMesh->GetProcMeshSection(0);
    TestTrue(TEXT("Rejected frames keep the previous section"),
        scratchSection && scratchSection->ProcIndexBuffer.Num() == slot.Indices.Num() &&
        scratchSection->ProcIndexBuffer[2] == 2);
    TestTrue(TEXT("Restored geometry still updates in place"),
        FLibraCpuRibbonSceneRenderer::UpdateMaterialPreviewMesh(*scratchMesh, slot, FTransform::Identity, true,
            scratch) == EPreviewWrite::Updated);
#endif
    auto crossVertices = std::array<liberafx::RenderVertex, 8>{};
    for (auto point = 0u; point < 2; ++point)
    {
        for (auto side = 0u; side < 2; ++side)
        {
            const auto offset = side ? 0.5f : -0.5f;
            auto& first = crossVertices[point * 2 + side];
            auto& second = crossVertices[4 + point * 2 + side];
            first.position[0] = second.position[0] = static_cast<float>(point);
            first.position[1] = offset;
            second.position[2] = offset;
            first.uv[0] = second.uv[0] = static_cast<float>(point);
            first.uv[1] = second.uv[1] = static_cast<float>(side);
            first.color[0] = second.color[0] = 0.375f;
            first.color[3] = second.color[3] = 0.75f;
        }
    }
    auto crossIndices = std::array<std::uint32_t, 12>{0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7};
    auto crossCommand = command;
    crossCommand.vertices = crossVertices.data();
    crossCommand.indices = crossIndices.data();
    const auto crossBatch = liberafx::RenderBatch{&crossCommand, 1};
    TestTrue(TEXT("Copies both Cross strips and their global indices"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, crossBatch));
    for (auto index = 0; index < 4; ++index)
    {
        TestEqual(TEXT("Cross UV0 is identical on both faces"),
            slot.MaterialVertices[index].uv[0], slot.MaterialVertices[index + 4].uv[0]);
        TestEqual(TEXT("Cross UV1 is identical on both faces"),
            slot.MaterialVertices[index].uv[1], slot.MaterialVertices[index + 4].uv[1]);
        TestEqual(TEXT("Cross linear color is identical on both faces"),
            slot.MaterialVertices[index].color[0], slot.MaterialVertices[index + 4].color[0]);
        TestEqual(TEXT("Cross alpha is identical on both faces"),
            slot.MaterialVertices[index].color[3], slot.MaterialVertices[index + 4].color[3]);
    }
    TestEqual(TEXT("Cross second face starts at its own vertices"), slot.Indices[6], uint32{4});
    auto direct = FLibraCpuRibbonSceneRenderer::FSlot{};
    direct.Direct = true;
    direct.VertexCapacity = 8;
    direct.IndexCapacity = 12;
    direct.DirectVertices.Reserve(direct.VertexCapacity);
    direct.Indices.Reserve(direct.IndexCapacity);
    if (!TestTrue(TEXT("Direct scene copies Cross into its native packet format"),
        FLibraCpuRibbonSceneRenderer::Copy(&direct, stamp, crossBatch)))
    {
        return false;
    }
    TestEqual(TEXT("Direct copy avoids legacy and intermediate vertex arrays"), direct.Vertices.Num(), 0);
    TestEqual(TEXT("Direct copy avoids intermediate material vertices"), direct.MaterialVertices.Num(), 0);
    TestEqual(TEXT("Direct copy owns all vertices"), direct.DirectVertices.Num(), 8);
    TestEqual(TEXT("Direct copy preserves exact linear color"), direct.DirectVertices[0].Color.X, 0.375f);
    TestEqual(TEXT("Direct copy preserves alpha"), direct.DirectVertices[0].Color.W, 0.75f);
    TestEqual(TEXT("Direct copy preserves indices"), direct.Indices[6], uint32{4});
    TestTrue(TEXT("Direct copy computes local bounds during the copy"),
        direct.DirectBounds.IsValid && direct.DirectBounds.Min.X == 0 &&
        direct.DirectBounds.Max.X == 1 && direct.DirectBounds.Min.Y == -0.5 &&
        direct.DirectBounds.Max.Z == 0.5);
    crossVertices[0].position[0] = 50;
    TestEqual(TEXT("Direct packet does not borrow Core"), direct.DirectVertices[0].Position.X, 0.0f);
    crossVertices[0].position[0] = 0;
    crossVertices[0].color[0] = 2;
    TestFalse(TEXT("Direct packet still rejects HDR color"),
        FLibraCpuRibbonSceneRenderer::Copy(&direct, stamp, crossBatch));
    crossVertices[0].color[0] = 0.375f;

    // PIE material preview slots skip only the unused legacy vertex copy:
    // material vertices, indices, stamp and every rejection are unchanged.
    auto reference = FLibraCpuRibbonSceneRenderer::FSlot{};
    reference.VertexCapacity = 8;
    reference.IndexCapacity = 12;
    auto materialOnly = FLibraCpuRibbonSceneRenderer::FSlot{};
    materialOnly.VertexCapacity = 8;
    materialOnly.IndexCapacity = 12;
    materialOnly.MaterialOnly = true;
    if (TestTrue(TEXT("Legacy reference copies Cross"),
            FLibraCpuRibbonSceneRenderer::Copy(&reference, stamp, crossBatch)) &&
        TestTrue(TEXT("Material-only slot copies Cross"),
            FLibraCpuRibbonSceneRenderer::Copy(&materialOnly, stamp, crossBatch)))
    {
        TestEqual(TEXT("Material-only slot builds no legacy vertices"), materialOnly.Vertices.Num(), 0);
        TestEqual(TEXT("Material-only slot keeps every material vertex"),
            materialOnly.MaterialVertices.Num(), reference.MaterialVertices.Num());
        for (auto index = 0; index < reference.MaterialVertices.Num() && index < materialOnly.MaterialVertices.Num(); ++index)
        {
            TestTrue(TEXT("Material-only vertex bytes match the legacy copy"),
                FMemory::Memcmp(&materialOnly.MaterialVertices[index], &reference.MaterialVertices[index],
                    sizeof(liberafx::RenderVertex)) == 0);
        }
        TestTrue(TEXT("Material-only indices match"), materialOnly.Indices == reference.Indices);
        TestEqual(TEXT("Material-only stamp matches"), materialOnly.Stamp.copySerial, reference.Stamp.copySerial);
    }
    crossVertices[0].color[0] = 2;
    TestFalse(TEXT("Material-only slot still rejects HDR color"),
        FLibraCpuRibbonSceneRenderer::Copy(&materialOnly, stamp, crossBatch));
    TestEqual(TEXT("Rejected material-only copy keeps no staged stamp"), materialOnly.Stamp.copySerial, uint64{0});
    crossVertices[0].position[0] = (std::numeric_limits<float>::infinity)();
    crossVertices[0].color[0] = 0.375f;
    TestFalse(TEXT("Material-only slot still rejects non-finite positions"),
        FLibraCpuRibbonSceneRenderer::Copy(&materialOnly, stamp, crossBatch));
    crossVertices[0].position[0] = 0;
    TestTrue(TEXT("Direct empty packet clears retained geometry"),
        FLibraCpuRibbonSceneRenderer::Copy(&direct, stamp, {nullptr, 0}));
    TestEqual(TEXT("Direct empty packet has no stale vertices"), direct.DirectVertices.Num(), 0);
    TestEqual(TEXT("Direct empty packet has no stale indices"), direct.Indices.Num(), 0);
    TestFalse(TEXT("Direct empty packet has no stale bounds"), direct.DirectBounds.IsValid != 0);
    for (auto point = 0; point < 2; ++point)
    {
        const auto first = point * 2;
        const auto second = 4 + first;
        for (auto axis = 0; axis < 3; ++axis)
        {
            TestEqual(TEXT("Cross copied faces share their centers"),
                slot.MaterialVertices[first].position[axis] + slot.MaterialVertices[first + 1].position[axis],
                slot.MaterialVertices[second].position[axis] + slot.MaterialVertices[second + 1].position[axis]);
        }
        TestEqual(TEXT("First face preserves full width"),
            slot.MaterialVertices[first + 1].position[1] - slot.MaterialVertices[first].position[1], 1.0f);
        TestEqual(TEXT("Second perpendicular face preserves full width"),
            slot.MaterialVertices[second + 1].position[2] - slot.MaterialVertices[second].position[2], 1.0f);
    }
    slot.IndexCapacity = 11;
    TestFalse(TEXT("Rejects Cross index capacity overflow"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, crossBatch));
    TestEqual(TEXT("Rejected geometry cannot retain a previous staged stamp"), slot.Stamp.copySerial, uint64{0});
    slot.IndexCapacity = 12;
    TestFalse(TEXT("Rejects an invalid strip topology"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, batch));
    indices[0] = 0;
    slot.VertexCapacity = 7;
    TestFalse(TEXT("Rejects capacity overflow"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, batch));
    slot.VertexCapacity = 8;
    vertices[0].color[0] = (std::numeric_limits<float>::quiet_NaN)();
    TestFalse(TEXT("Rejects non-finite color"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, batch));
    TestTrue(TEXT("Empty frame clears prior geometry"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, {nullptr, 0}));
    TestEqual(TEXT("No stale vertices"), slot.Vertices.Num(), 0);
    TestEqual(TEXT("No stale material vertices"), slot.MaterialVertices.Num(), 0);
    TestEqual(TEXT("No stale indices"), slot.Indices.Num(), 0);
    auto terminalStamp = liberafx::topology::CpuRibbonCpuStamp{};
    terminalStamp.copySerial = 2;
    TestTrue(TEXT("Natural finish accepts a terminal empty frame"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, terminalStamp, {nullptr, 0}));
    TestEqual(TEXT("Terminal empty frame keeps its serial"), slot.Stamp.copySerial, terminalStamp.copySerial);
    TestEqual(TEXT("Terminal empty frame has no live epoch"), slot.Stamp.epoch, uint64{0});
    TestFalse(TEXT("Terminal frame cannot carry geometry"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, terminalStamp, batch));
    terminalStamp.epoch = 1;
    TestFalse(TEXT("Partially specified terminal stamp is rejected"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, terminalStamp, {nullptr, 0}));
    vertices[0].color[0] = 2;
    TestFalse(TEXT("HDR colors are not silently clamped"),
        FLibraCpuRibbonSceneRenderer::Copy(&slot, stamp, batch));
    return true;
}

#endif
