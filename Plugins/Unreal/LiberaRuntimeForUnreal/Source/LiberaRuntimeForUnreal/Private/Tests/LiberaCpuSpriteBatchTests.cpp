// #265 draw batching (docs/design/draw-batching.md): several effects' CPU sprites drawn as one batch give each effect
// the instances it gets drawn alone. The fountain's live particles (Core host, 90 frames) are packed once and drawn as
// three members that differ in everything a batch keeps per member: view, Draw Matrix, instance origin (one 40 m
// away), Draw scale and quality tier. Each member alone and the batch (LiberaCpuSpriteBatches::BuildFrame)
// go through FLiberaGpuCpuSprites and are read back; every particle's instance (found by the slot each instance
// draws, so the batch's own draw order does not matter) must match within float tolerance, its translation moved by
// the member's origin offset. A sorted batch sorts every member's particles together in the first member's view.
// Pass -LiberaCpuSpriteParityPackage=<absolute engine-fountain-sim-1k.lfxp> (as Libera.GPU.CpuSprites.Parity).
#include "Render/LiberaCpuSpriteBatches.h"
#include "Render/LiberaSpawnableRenderStateImpl.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "liberafx/engine/Renderer/LbCpuSpriteGpu.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCpuSpriteBatchTest, "Libera.GPU.CpuSprites.Batch",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaCpuSpriteBatchTest::RunTest(const FString&)
{
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
    {
        AddError(TEXT("A real SM5 GPU is required for this test."));
        return false;
    }
    auto path = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaCpuSpriteParityPackage="), path) || FPaths::IsRelative(path))
    {
        AddError(TEXT("Supply -LiberaCpuSpriteParityPackage=<absolute engine-fountain-sim-1k.lfxp>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    auto package = liberafx::SpawnablePackage{};
    if (!TestTrue(TEXT("Package loads"), FFileHelper::LoadFileToArray(bytes, *path) &&
            liberafx::loadSpawnablePackage(bytes.GetData(), bytes.Num(), package) == liberafx::Result::Ok))
        return false;
    auto description = liberafx::draw::RenderDescription{};
    if (!TestTrue(TEXT("Render configuration"), liberafx::draw::describeRender(package.rootRenderConfiguration.data(),
            package.rootRenderConfiguration.size(), description) == liberafx::Result::Ok))
        return false;
    const auto* found = static_cast<const liberafx::draw::Draw*>(nullptr);
    for (const auto& item : description.draws)
        if (item.kind == liberafx::draw::Kind::Sprite && item.gpuRenderGraph) found = &item;
    if (!TestNotNull(TEXT("A CPU sprite with a GPU Render Graph"), found)) return false;
    auto host = std::unique_ptr<liberafx::SpawnableHost>{};
    if (!TestTrue(TEXT("Host"), liberafx::SpawnableHost::create(package, liberafx::SpawnableHostOptions{}, host) == liberafx::Result::Ok))
        return false;
    auto time = 0.0;
    host->advance(0, 0);
    for (auto frame = 0; frame < 90; ++frame) host->advance(time += 1.0 / 60.0, 1.0 / 60.0);
    const auto customSlots = static_cast<int32>(found->renderGraph->customSlotCount());
    auto count = std::size_t{};
    host->cpuParticleCount(liberafx::SpawnableScope{}, found->systemNodeId.data(), count);
    if (!TestTrue(TEXT("The fountain has particles"), count > 16)) return false;
    auto particles = TArray<liberafx::RenderParticle>{};
    auto custom = TArray<double>{};
    particles.SetNum(int32(count));
    custom.SetNumZeroed(int32(count) * customSlots);
    auto written = std::size_t{};
    if (!TestTrue(TEXT("Particles read"), host->cpuParticleReadRender(liberafx::SpawnableScope{}, found->systemNodeId.data(), 0,
            particles.GetData(), count, written, customSlots ? custom.GetData() : nullptr, std::size_t(customSlots)) ==
            liberafx::Result::Ok && written == count))
        return false;
    double lanes[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (!TestTrue(TEXT("Basis"), liberafx::convertCoordinates(liberafx::CoordinateBasis::unreal(),
            liberafx::SpatialValueKind::CanonicalDrawTransform, true, lanes, 16, lanes) == liberafx::Result::Ok))
        return false;
    // Three members: their own camera, Draw Matrix (a turn and an offset), origin, Draw scale and tier.
    struct FMemberCase
    {
        double View[16];
        double Context[16];
        FVector Origin;
        float Scale;
        uint32 Tier;
    };
    const FMemberCase cases[]{
        {{1, 0, 0, 0.3, 0, 0, 1, -6, 0, 1, 0, 1.2, 0, 0, 0, 1}, {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1},
            FVector(120, -40, 15), 1.0f, 0},
        {{0, 0, -1, 5, 1, 0, 0, 0.5, 0, -1, 0, 2, 0, 0, 0, 1}, {0, -1, 0, 0.4, 1, 0, 0, -0.2, 0, 0, 1, 0.1, 0, 0, 0, 1},
            FVector(4120, 260, -35), 1.6f, 2},
        {{1, 0, 0, -2, 0, 0, 1, -9, 0, 1, 0, 0, 0, 0, 0, 1}, {0.5, 0, 0, 1, 0, 0.5, 0, 0, 0, 0, 0.5, -0.5, 0, 0, 0, 1},
            FVector(119.5, -40.25, 16), 0.7f, 5},
    };
    // #574: the number that lets draws share a batch is the same for the same chain, and another one for each setting of it.
    {
        const auto number = [](const liberafx::draw::Draw& draw) {
            auto sprites = FLiberaGpuCpuSprites{};
            return sprites.Configure(draw) ? sprites.ChainHash() : 0;
        };
        auto numbers = TSet<uint64>{};
        const auto add = [&](auto change) {
            auto draw = *found;
            change(draw);
            numbers.Add(number(draw));
        };
        TestTrue(TEXT("The same chain has the same number"), number(*found) != 0 && number(*found) == number(*found));
        add([](auto&) {});
        add([](auto& draw) { draw.frameBlend = !draw.frameBlend; });
        add([](auto& draw) { draw.sortMode = liberafx::ParticleSortMode::Distance; });
        add([](auto& draw) { draw.sortMethod = static_cast<decltype(draw.sortMethod)>(1); });
        add([](auto& draw) { draw.sortResolution += 1; });
        add([](auto& draw) { draw.bounds.mode = liberafx::draw::BoundsMode::Fixed; draw.bounds.extent[0] = 7; });
        add([](auto& draw) { draw.bounds.mode = liberafx::draw::BoundsMode::Fixed; draw.bounds.extent[0] = 8; });
        TestEqual(TEXT("Each setting of the chain has a number of its own"), numbers.Num(), 7);
    }
    for (const auto sorted : {false, true})
    {
        auto draw = *found;
        if (sorted) draw.sortMode = liberafx::ParticleSortMode::Distance;
        auto sprites = FLiberaGpuCpuSprites{};
        if (!TestTrue(TEXT("GPU writer"), sprites.Configure(draw))) return false;
        auto members = TArray<FLiberaGpuCpuSpriteFrame>{};
        for (const auto& item : cases)
        {
            auto& frame = members.AddDefaulted_GetRef();
            frame.Count = int32(count);
            frame.ParticleLayout = draw.gpuRenderGraph->particleLayout;
            frame.Particles.SetNumUninitialized(int32(count * liberafx::gpu::gpuParticleWords(frame.ParticleLayout)));
            frame.Custom.SetNumUninitialized(int32(count * draw.gpuRenderGraph->customStride));
            if (!TestTrue(TEXT("Pack"), liberafx::packCpuSpriteGpuParticles(*draw.gpuRenderGraph, particles.GetData(), count,
                    customSlots ? custom.GetData() : nullptr, std::size_t(customSlots), frame.Particles.GetData(),
                    frame.Custom.IsEmpty() ? nullptr : frame.Custom.GetData()) == liberafx::Result::Ok))
                return false;
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column)
                {
                    frame.View.M[row][column] = float(item.View[row * 4 + column]);
                    frame.Draw.M[row][column] = float(item.Context[row * 4 + column]);
                    frame.EffectToHost.M[row][column] = float(lanes[row * 4 + column]);
                }
            frame.HostOrigin = item.Origin;
            frame.SizeScale = float(draw.drawScale) * item.Scale;
            frame.QualityTier = item.Tier;
        }
        // Each member alone: its instance per drawn slot.
        auto alone = TArray<TArray<float>>{};
        for (const auto& frame : members)
        {
            auto instances = TArray<float>{};
            auto channels = TArray<float>{};
            auto slots = TArray<uint32>{};
            if (!TestTrue(TEXT("Member read back"), sprites.ReadInstances(frame, instances, channels, slots))) return false;
            auto bySlot = TArray<float>{};
            bySlot.SetNumZeroed(instances.Num());
            for (auto index = 0; index < slots.Num(); ++index)
                if (slots[index] < uint32(count)) FMemory::Memcpy(&bySlot[slots[index] * 16], &instances[index * 16], 16 * sizeof(float));
            alone.Add(MoveTemp(bySlot));
        }
        auto parts = TArray<TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>>{};
        for (const auto& frame : members) parts.Add(MakeShared<FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>(frame));
        const auto batch = LiberaCpuSpriteBatches::BuildFrame(parts);
        if (!TestTrue(TEXT("Batch frame"), batch.IsValid() && batch->Count == int32(count) * members.Num() &&
                batch->Segments.Num() == members.Num() * FLiberaGpuCpuSpriteFrame::kLbSegmentVectors))
            return false;
        auto instances = TArray<float>{};
        auto channels = TArray<float>{};
        auto slots = TArray<uint32>{};
        if (!TestTrue(TEXT("Batch read back"), sprites.ReadInstances(*batch, instances, channels, slots))) return false;
        auto worst = 0.0;
        auto mismatches = 0;
        for (auto index = 0; index < slots.Num(); ++index)
        {
            const auto slot = int32(slots[index]);
            const auto member = slot / int32(count);
            const auto local = slot % int32(count);
            if (member < 0 || member >= members.Num()) { ++mismatches; continue; }
            const auto offset = members[member].HostOrigin - members[0].HostOrigin;
            const auto* got = instances.GetData() + index * 16;
            const auto* expected = alone[member].GetData() + local * 16;
            for (auto lane = 0; lane < 16; ++lane)
            {
                // Rows 0-2 lane 3 are translations: the batch's are relative to the first member's origin.
                const auto shift = lane == 3 ? offset.X : lane == 7 ? offset.Y : lane == 11 ? offset.Z : 0.0;
                const auto difference = FMath::Abs(double(got[lane]) - (double(expected[lane]) + shift));
                const auto scale = FMath::Max(1.0, FMath::Abs(double(expected[lane]) + shift));
                worst = FMath::Max(worst, difference / scale);
                if (difference > 2e-4 * scale) ++mismatches;
            }
        }
        AddInfo(FString::Printf(TEXT("%s batch of %d members, %d instances: worst relative difference %.3g"),
            sorted ? TEXT("Sorted") : TEXT("Unsorted"), members.Num(), slots.Num(), worst));
        TestEqual(TEXT("Every batched instance is its member's instance drawn alone"), mismatches, 0);
        TestEqual(TEXT("Every particle is drawn"), slots.Num(), int32(count) * members.Num());
    }
    return true;
}

// #388: a draw gives the render thread the same few frames again and again, and never one that somebody still reads.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaKeptRenderDataTest, "Libera.Runtime.KeptRenderData",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLiberaKeptRenderDataTest::RunTest(const FString&)
{
    auto kept = TLiberaKeptData<FLiberaGpuCpuSpriteFrame>{};
    auto reading = TArray<TSharedPtr<const FLiberaGpuCpuSpriteFrame, ESPMode::ThreadSafe>>{}; // the two last frames
    auto memory = TSet<const uint32*>{};
    auto readersKeepTheirs = true;
    auto lastNew = -1; // the last step with memory not seen before
    for (auto step = 0; step < 100; ++step)
    {
        const auto frame = kept.Take();
        frame->Particles.SetNumUninitialized(4000 - step % 7, EAllowShrinking::No);
        frame->Particles[0] = uint32(step);
        auto known = false;
        memory.Add(frame->Particles.GetData(), &known);
        if (!known) lastNew = step;
        reading.Add(frame);
        if (reading.Num() > 2) reading.RemoveAt(0);
        for (auto index = 0; index < reading.Num(); ++index)
            readersKeepTheirs &= reading[index]->Particles[0] == uint32(step + 1 + index - reading.Num());
    }
    TestTrue(TEXT("A frame that is still read is not written"), readersKeepTheirs);
    TestEqual(TEXT("Frames for two readers and one writer"), kept.Num(), 3);
    // A frame first made for fewer particles than the most (4,000 at each seventh step) grows once, with room to spare.
    AddInfo(FString::Printf(TEXT("%d pieces of memory, the last new one at step %d"), memory.Num(), lastNew));
    TestTrue(TEXT("Each frame's memory grows at most once"), memory.Num() <= 6);
    TestTrue(TEXT("After each frame has held the most, nothing is allocated"), lastNew < 21);
    return !HasAnyErrors();
}
#endif
