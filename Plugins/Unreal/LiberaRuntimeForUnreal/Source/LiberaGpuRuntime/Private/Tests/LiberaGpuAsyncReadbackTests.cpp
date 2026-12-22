#if WITH_DEV_AUTOMATION_TESTS
#include "../LiberaGpuAsyncReadback.h"
#include "../LiberaGpuCpuSpriteBounds.h"
#include "LiberaTestFrame.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"

// #306: a readback whose second copy is queued but not recorded yet is not ready, however finished its first copy is
// (the engine's IsReady() says it is). Two copies of one draw in one graph depend on it. The stress run over the real
// path is Tools/Stress-UnrealReadbacks.py.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuAsyncReadbackTest, "Libera.GPU.AsyncReadback.QueuedCopy",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuAsyncReadbackTest::RunTest(const FString&)
{
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The readback needs a GPU."));
    auto firstReady = false, queuedReady = true, secondReady = false;
    uint32 values[2]{};
    ENQUEUE_RENDER_COMMAND(LiberaGpuAsyncReadbackTest)([&](FRHICommandListImmediate& commands)
    {
        FLiberaGpuAsyncBufferReadback readback;
        for (auto copy = 0; copy < 2; ++copy)
        {
            FRDGBuilder graph(commands);
            const auto buffer = graph.CreateBuffer(FRDGBufferDesc::CreateStructuredDesc(4, 16), TEXT("LiberaGpu.AsyncReadbackTest"));
            AddClearUAVPass(graph, graph.CreateUAV(buffer), uint32(copy + 1));
            readback.Enqueue(graph, buffer, 64, TEXT("LiberaGpu.AsyncReadbackTest"));
            if (copy == 1) queuedReady = readback.IsReady();
            graph.Execute();
            commands.SubmitAndBlockUntilGPUIdle();
            (copy == 0 ? firstReady : secondReady) = readback.IsReady();
            if (!readback.IsReady()) return;
            if (const auto* data = static_cast<const uint32*>(readback.Get().Lock(64))) values[copy] = data[15];
            readback.Get().Unlock();
        }
    });
    FlushRenderingCommands();
    TestTrue(TEXT("The first copy finished"), firstReady);
    TestFalse(TEXT("The second copy is not ready before it is recorded"), queuedReady);
    TestTrue(TEXT("The second copy finished"), secondReady);
    TestEqual(TEXT("The first copy's data"), values[0], 1u);
    TestEqual(TEXT("The second copy's data"), values[1], 2u);
    return !HasAnyErrors();
}

// #306: the copies of a draw for several views update one bounds object in one graph. Each queues its own slot; with none
// free it queues nothing and the reach stays. Before the fix the second copy queued the first one's slot again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuCpuSpriteBoundsSlotsTest, "Libera.GPU.AsyncReadback.SpriteBoundsSlots",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuCpuSpriteBoundsSlotsTest::RunTest(const FString&)
{
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The readback needs a GPU."));
    TArray<int32> slots;
    TArray<double> margins;
    ENQUEUE_RENDER_COMMAND(LiberaGpuCpuSpriteBoundsSlotsTest)([&](FRHICommandListImmediate& commands)
    {
        FLiberaGpuCpuSpriteBounds bounds;
        FLiberaGpuCpuSpriteFrame frame;
        frame.Positions.valid = true; // a point at the origin
        for (auto step = 0; step < 2; ++step)
        {
            FRDGBuilder graph(commands);
            for (auto view = 0; view < 3; ++view)
            {
                // One unit-size sprite at the origin, then one of size 3.
                const auto size = step == 0 ? 1.0f : 3.0f;
                const float rows[16]{size, 0, 0, 0, 0, size, 0, 0, 0, 0, size, 0, 1, 1, 1, 1};
                const auto instances = CreateStructuredBuffer(graph, TEXT("LiberaGpu.BoundsSlotsTest"), 16, 4, rows, sizeof(rows));
                slots.Add(bounds.Update(graph, instances, 1, frame, FLiberaGpuFlowStep{}, nullptr));
                FScopeLock guard(&bounds.Lock);
                margins.Add(bounds.Reach.known() ? bounds.Reach.margin() : -1);
            }
            graph.Execute();
            commands.SubmitAndBlockUntilGPUIdle();
        }
    });
    FlushRenderingCommands();
    const int32 expected[6]{0, 1, -1, 0, 1, -1};
    for (auto index = 0; index < 6; ++index)
        TestEqual(FString::Printf(TEXT("Graph %d, view %d: the slot"), index / 3, index % 3), slots[index], expected[index]);
    TestTrue(TEXT("Nothing is measured before a download finished"), margins[0] < 0 && margins[1] < 0 && margins[2] < 0);
    // The unit quad reaches 0.5 past its position; the margin is 25 % more.
    TestEqual(TEXT("The first downloads give the reach of the first sprite"), margins[3], 0.625, 1e-6);
    TestEqual(TEXT("The reach stays for the second view"), margins[4], margins[3]);
    TestEqual(TEXT("The reach stays when no slot is free"), margins[5], margins[3]);
    return !HasAnyErrors();
}

// #310: the reach the GPU reduces to one number is Core's (cpuSpriteGpuReach) over the same instances, for turned,
// mirrored, hidden and non-finite ones and a mesh box off its origin.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuInstanceReachTest, "Libera.GPU.AsyncReadback.InstanceReach",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuInstanceReachTest::RunTest(const FString&)
{
    if (GUsingNullRHI) return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("The readback needs a GPU."));
    auto random = FRandomStream(310);
    for (const auto count : {1, 63, 65, 1000, 20000})
        for (const auto hidden : {false, true})
        {
            TArray<float> rows;
            rows.SetNumZeroed(count * 16);
            FLiberaGpuCpuSpriteFrame frame;
            frame.MeshCentre = FVector(0.25, -0.5, 1);
            frame.MeshExtent = FVector(0.5, 1.5, 2);
            frame.Positions.valid = true;
            for (auto axis = 0; axis < 3; ++axis)
            {
                frame.Positions.min[axis] = -100;
                frame.Positions.max[axis] = 100;
            }
            for (auto index = 0; index < count && !hidden; ++index)
            {
                if (index % 7 == 3) continue; // hidden
                for (auto lane = 0; lane < 12; ++lane)
                    rows[index * 16 + lane] = lane % 4 == 3 ? random.FRandRange(-100.0f, 100.0f) : random.FRandRange(-4.0f, 4.0f);
                if (index % 11 == 5) rows[index * 16 + 2] = std::numeric_limits<float>::infinity();
                if (index % 13 == 6) rows[index * 16 + 7] = std::numeric_limits<float>::quiet_NaN();
            }
            auto measured = -1.0;
            ENQUEUE_RENDER_COMMAND(LiberaGpuInstanceReachTest)([&](FRHICommandListImmediate& commands)
            {
                FLiberaGpuCpuSpriteBounds bounds;
                for (auto step = 0; step < 2; ++step) // the second one reads the first one's number
                {
                    FRDGBuilder graph(commands);
                    const auto instances = CreateStructuredBuffer(graph, TEXT("LiberaGpu.InstanceReachTest"), 16, count * 4,
                        rows.GetData(), rows.Num() * sizeof(float));
                    bounds.Update(graph, instances, uint32(count), frame, FLiberaGpuFlowStep{}, nullptr);
                    graph.Execute();
                    commands.SubmitAndBlockUntilGPUIdle();
                }
                FScopeLock guard(&bounds.Lock);
                measured = bounds.Reach.known() ? bounds.Reach.margin() / 1.25 : -1;
            });
            FlushRenderingCommands();
            const double centre[3]{frame.MeshCentre.X, frame.MeshCentre.Y, frame.MeshCentre.Z};
            const double extent[3]{frame.MeshExtent.X, frame.MeshExtent.Y, frame.MeshExtent.Z};
            const auto reference = liberafx::cpuSpriteGpuReach(rows.GetData(), count, centre, extent, frame.Positions);
            TestEqual(FString::Printf(TEXT("%d instances%s: the reach"), count, hidden ? TEXT(", all hidden") : TEXT("")),
                measured, reference, 1e-3);
            if (hidden) TestTrue(TEXT("Hidden instances give no reach"), reference < 0);
            LiberaTestFrame::End();
        }
    return !HasAnyErrors();
}
#endif
