#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestFrame.h"
#include "LiberaTestWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectHash.h"

// GPU particles as Topology sources (#82 W6-2) on a real RHI: curl particles with a
// Trail, a Chain, a Radial and the restored rules (Spatial, Shortest Path, Propagation,
// Sequential and a Filtered Chain) and Custom Topologies (the rule graph on the interpreter) that the GPU builds from its particle buffer. The test
// reads the counters back (only the test does: playback never reads) and checks the
// built points: the strips have points and segments, the draw arguments cover them,
// positions are finite and u runs 0..1 along a strip.
// Fixtures: `CommentImageSmokeTests --topology-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuTopologyTest, "Libera.Runtime.GpuTopology",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuTopologyTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaTopologyFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaTopologyFixtures"));
    }
    if (GUsingNullRHI)
    {
        return LiberaTestSkip::Skip(*this, TEXT("rhi:real"), TEXT("GPU topologies need a real RHI."));
    }
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world))
    {
        return false;
    }
    ON_SCOPE_EXIT
    {
        LiberaTestWorld::Destroy(world);
    };
    const TCHAR *names[] = {TEXT("gpu-trail"), TEXT("gpu-chain"), TEXT("gpu-radial"), TEXT("gpu-spatial"),
                            TEXT("gpu-shortest-path"), TEXT("gpu-propagation"), TEXT("gpu-sequential"), TEXT("gpu-filtered"),
                            TEXT("gpu-custom"), TEXT("gpu-custom-nearest"), TEXT("gpu-chain-loop"), TEXT("gpu-chain-placed"),
                            TEXT("gpu-interpolated"), TEXT("gpu-surface"), TEXT("gpu-seams")};
    constexpr auto count = int32(UE_ARRAY_COUNT(names));
    ULiberaSpawnableComponent *effects[count] = {};
    for (auto i = 0; i < count; ++i)
    {
        TArray<uint8> bytes;
        if (!TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(names[i]) + TEXT(".lfxp")))))
        {
            return false;
        }
        auto *package = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        effect->EffectAxes = FIntVector(1, 2, 3);
        effect->HostUnitsPerMetre = 1;
        auto *camera = NewObject<UCameraComponent>(actor);
        camera->RegisterComponent();
        camera->SetWorldLocation(FVector(0, -10, 1));
        effect->EffectCameraOverride = camera;
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto prepared = effect->Prewarm();
        const auto played = effect->Play();
        AddInfo(FString::Printf(TEXT("%s prepare=%d play=%d detail=%s"), names[i], static_cast<int32>(prepared),
                                static_cast<int32>(played), *effect->LastError));
        if (!TestEqual(TEXT("Prepare"), prepared, ELiberaRuntimeResult::Ok) || !TestEqual(TEXT("Play"), played, ELiberaRuntimeResult::Ok))
        {
            return false;
        }
        effects[i] = effect;
    }
    for (auto step = 0; step < 30; ++step)
    {
        for (auto *effect : effects)
        {
            effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            effect->UpdateOwnerPresentation();
        }
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    }
    LiberaTestFrame::End();
    // #92: mean built point (effect world) per fixture; gpu-chain-placed is gpu-chain drawn by a Direct Draw at
    // (1000, 0, 500); the system's own Draw Matrix does not apply to it (#286: one Draw Matrix per point).
    FVector3f means[count] = {};
    for (auto i = 0; i < count; ++i)
    {
        TestTrue(FString::Printf(TEXT("%s has no error (%s)"), names[i], *effects[i]->LastError), effects[i]->LastError.IsEmpty());
        TArray<UObject *> objects;
        GetObjectsWithOuter(effects[i]->GetOwner(), objects, EGetObjectsFlags::None);
        ULiberaGpuEffectRuntime *gpu = nullptr;
        for (auto *object : objects)
        {
            if (auto *runtime = Cast<ULiberaGpuEffectRuntime>(object); runtime && runtime->HasRuntimeState())
            {
                gpu = runtime;
            }
        }
        if (!TestNotNull(FString::Printf(TEXT("%s runs its GPU particles"), names[i]), gpu) ||
            !TestEqual(FString::Printf(TEXT("%s has one GPU topology"), names[i]), gpu->GetTopologyCount(), 1))
        {
            continue;
        }
        TArray<uint32> counters;
        TArray<FVector4f> points;
        FString report;
        if (!TestTrue(FString::Printf(TEXT("%s topology readback (%s)"), names[i], *report), gpu->ReadTopologyForTest(0, 64, counters, points, report)))
        {
            continue;
        }
        const auto built = counters[0], segments = counters[1], vertices = counters[4];
        AddInfo(FString::Printf(TEXT("%s: points=%u segments=%u vertices=%u instances=%u"), names[i], built, segments, vertices, counters[5]));
        TestTrue(FString::Printf(TEXT("%s builds points"), names[i]), built >= 2);
        TestTrue(FString::Printf(TEXT("%s builds segments"), names[i]), segments >= 1 && segments < built);
        TestEqual(FString::Printf(TEXT("%s draws six vertices per segment"), names[i]), vertices, segments * 6);
        TestEqual(FString::Printf(TEXT("%s draws one instance"), names[i]), counters[5], 1u);
        const auto shown = FMath::Min<int32>(int32(built), points.Num() / 3);
        auto finite = true, inStrip = true, spareLane = true;
        auto spares = 0;
        for (auto p = 0; p < shown; ++p)
        {
            const auto &position = points[p * 3];
            const auto &along = points[p * 3 + 2];
            finite &= FMath::IsFinite(position.X) && FMath::IsFinite(position.Y) && FMath::IsFinite(position.Z) && position.W >= 0;
            inStrip &= along.X >= -1e-4f;
            // #301: lane y is the spare side direction, packed as a float in [2, 4), or 0 (no turn).
            spareLane &= along.Y == 0 || (along.Y >= 2 && along.Y < 4);
            spares += along.Y != 0 ? 1 : 0;
        }
        TestTrue(FString::Printf(TEXT("%s points are finite with nonnegative widths"), names[i]), finite);
        TestTrue(FString::Printf(TEXT("%s u runs along the strips"), names[i]), inStrip);
        TestTrue(FString::Printf(TEXT("%s keeps a spare side direction or none"), names[i]), spareLane);
        if (FCString::Strcmp(names[i], TEXT("gpu-chain")) == 0) TestTrue(TEXT("gpu-chain stores spare side directions"), spares > 0);
        for (auto p = 0; p < shown; ++p) means[i] += FVector3f(points[p * 3]) / float(FMath::Max(shown, 1));
        if (FCString::Strcmp(names[i], TEXT("gpu-surface")) == 0) // #479
            TestEqual(TEXT("gpu-surface joins 42 particles along the 120 edges of a ball"), segments, 120u);
        if (FCString::Strcmp(names[i], TEXT("gpu-seams")) == 0) // #479 Merge Distance
            TestEqual(TEXT("gpu-seams joins 8 particles along the 18 lines of a box"), segments, 18u);
        if (FCString::Strcmp(names[i], TEXT("gpu-interpolated")) == 0)
        {
            // #409: Interpolate (Linear, 8 pieces): seven points between two particles, on the straight line between them.
            // Same check as Unity and Godot.
            constexpr auto pieces = 8;
            TestEqual(TEXT("gpu-interpolated divides every link into 8"), segments % pieces, 0u);
            auto added = 0;
            for (auto p = 0; p < shown; ++p)
            {
                uint32 first = 0;
                FMemory::Memcpy(&first, &points[p * 3 + 2].Z, sizeof first);
                const auto step = (p - int32(first & 0x7fffffffu)) % pieces, from = p - step;
                if (step == 0 || from + pieces >= shown) continue;
                const auto a = FVector3f(points[from * 3]), b = FVector3f(points[(from + pieces) * 3]), here = FVector3f(points[p * 3]);
                const auto expected = FMath::Lerp(a, b, step / float(pieces));
                TestTrue(FString::Printf(TEXT("gpu-interpolated point %d lies on its link (%s for %s)"), p, *here.ToString(), *expected.ToString()),
                    (here - expected).Size() <= 1e-3f + 1e-4f * (b - a).Size());
                added += (b - a).Size() > 1e-3f ? 1 : 0;
            }
            AddInfo(FString::Printf(TEXT("gpu-interpolated added points checked: %d"), added));
            TestTrue(TEXT("gpu-interpolated puts points between the particles"), added >= pieces - 1);
        }
        if (FCString::Strcmp(names[i], TEXT("gpu-chain-loop")) == 0)
        {
            // #186: the Loop closes every strip of three or more points: bit 31 on its first index marks it, and its last
            // point is the seam, the first point again with U at the loop length (1, Stretch). Same check as Unity and Godot.
            const auto bits = [](float value) {
                uint32 result = 0;
                FMemory::Memcpy(&result, &value, sizeof result);
                return result;
            };
            auto closed = 0;
            for (auto p = 0; p < shown; ++p)
            {
                const auto firstBits = bits(points[p * 3 + 2].Z);
                const auto last = bits(points[p * 3 + 2].W);
                if ((firstBits & 0x7fffffffu) != uint32(p) || (firstBits & 0x80000000u) == 0 || last >= uint32(shown)) continue;
                ++closed;
                TestTrue(FString::Printf(TEXT("gpu-chain-loop closes strip %d at its seam %u (u %f)"), p, last, points[last * 3 + 2].X),
                    points[last * 3] == points[p * 3] && FMath::Abs(points[last * 3 + 2].X - 1) < 1e-4f);
            }
            AddInfo(FString::Printf(TEXT("gpu-chain-loop closed strips seen: %d"), closed));
            TestTrue(TEXT("gpu-chain-loop closes its strips"), closed >= 1);
        }
    }
    // By name: the list of fixtures grows.
    const auto meanOf = [&](const TCHAR *name) {
        for (auto i = 0; i < count; ++i)
        {
            if (FCString::Strcmp(names[i], name) == 0) return means[i];
        }
        AddError(FString::Printf(TEXT("%s is not among the fixtures"), name));
        return FVector3f::ZeroVector;
    };
    const auto offset = meanOf(TEXT("gpu-chain-placed")) - meanOf(TEXT("gpu-chain"));
    AddInfo(FString::Printf(TEXT("gpu-chain-placed - gpu-chain mean point: %s"), *offset.ToString()));
    TestTrue(TEXT("The placed GPU Chain is built in effect world (system Draw Matrix x Ribbon renderer Matrix)"),
        FMath::Abs(offset.X - 1000) < 100 && FMath::Abs(offset.Y) < 100 && FMath::Abs(offset.Z - 500) < 100);
    return true;
}
#endif
