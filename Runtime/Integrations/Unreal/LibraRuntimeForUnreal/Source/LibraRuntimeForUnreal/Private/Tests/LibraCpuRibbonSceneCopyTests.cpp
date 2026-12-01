#if WITH_DEV_AUTOMATION_TESTS

#include "LibraCpuRibbonSceneRenderer.h"
#include "Misc/AutomationTest.h"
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
    vertices[0].position[0] = 100;
    indices[0] = 7;
    TestEqual(TEXT("Vertex copy does not borrow Core"), slot.Vertices[0].Position.X, 0.0f);
    TestEqual(TEXT("Index copy does not borrow Core"), slot.Indices[0], uint32{0});
    TestEqual(TEXT("Material packet does not borrow Core"), slot.MaterialVertices[0].position[0], 0.0f);
    TestEqual(TEXT("Direct material packet keeps linear RGBA without 8-bit quantization"),
        slot.MaterialVertices[0].color[0], 0.123456f);
    TestEqual(TEXT("Direct material packet keeps alpha"), slot.MaterialVertices[0].color[3], 0.75f);
    TestEqual(TEXT("Direct material packet keeps UV0"), slot.MaterialVertices[0].uv[0], 0.125f);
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
    TestTrue(TEXT("Direct empty packet clears retained geometry"),
        FLibraCpuRibbonSceneRenderer::Copy(&direct, stamp, {nullptr, 0}));
    TestEqual(TEXT("Direct empty packet has no stale vertices"), direct.DirectVertices.Num(), 0);
    TestEqual(TEXT("Direct empty packet has no stale indices"), direct.Indices.Num(), 0);
    TestFalse(TEXT("Direct empty packet has no stale bounds"), direct.DirectBounds.IsValid);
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
