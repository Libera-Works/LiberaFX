#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/SkeletalMeshActor.h"
#include "Camera/CameraActor.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/WorldSettings.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Samples/LiberaClipSample.h"
#include "Samples/LiberaHumanoidTable.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

// #287, #449: the level for effects in animations that the plugin ships plays for one round, at 60, 30 and 47 frames a second. What has
// to happen when is the table in the figure's file (Humanoid.glb, written by Tools/HumanoidModel/events.py):
// - every landing of a foot starts its dust once, in that frame, on the ground where the foot is then, and nothing else starts dust;
// - every cut starts the trail once and ends it at its end; each frame in between adds one particle, in the middle of the blade as
//   it is drawn in that frame, with the direction of the blade.
// When the assets are out of date: Tools/Write-UnrealClipSample.py. Fixture: Humanoid.glb of `CommentImageSmokeTests
// --particle-sample-fixtures <dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaClipSampleShippedTest, "Libera.Runtime.ClipSampleShipped",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaClipSampleTests_detail
{
// "Blade" in Editor/Assets/Samples/SwordTrail.lfxproj, whose ids stay when it is written again.
static const FGuid TrailParticles(0x605142ee, 0x72c543ad, 0x98e599b9, 0x5181203c);
constexpr auto kLbHalfBlade = 45.0; // cm from the tip to the middle
constexpr auto kLbBesideFoot = 16.0; // cm on the ground, from the dust to the middle of the foot's bones
constexpr auto kLbWalk = 64 / 60.0; // seconds of one round of the walk

struct FExpected
{
    TArray<FLiberaHumanoidTable::FLanding> Landings; // with the times of the show
    TArray<TPair<double, double>> Cuts;
};

static FExpected expect(const FLiberaHumanoidTable& table)
{
    FExpected found;
    for (const auto& shown : table.Shown)
    {
        const auto& events = table.Clips.FindChecked(shown.Clip);
        for (const auto& [from, to] : events.Trail) found.Cuts.Emplace(shown.From + from, shown.From + to);
        for (auto start = shown.From; start == shown.From || (shown.Clip == TEXT("Walk") && start < shown.To); start += kLbWalk)
            for (auto landing : events.Landings)
            {
                landing.Time += start;
                if (landing.Time < shown.To) found.Landings.Add(landing);
            }
    }
    return found;
}

static bool play(FAutomationTestBase& test, const FLiberaHumanoidTable& table, const FExpected& expected, int32 rate)
{
    const auto path = FString(FLiberaClipSample::Folder) + FLiberaClipSample::Level;
    // A copy of the level for each round, named and marked as Play In Editor does it: the show finds its figure by that name.
    auto* package = LoadPackage(CreatePackage(*UWorld::ConvertToPIEPackageName(path, rate)), *path, LOAD_None);
    if (package) package->SetPIEInstanceID(rate); // loading takes it away
    auto* world = package ? UWorld::FindWorldInPackage(package) : nullptr;
    if (!test.TestNotNull(TEXT("the shipped level"), world)) return false;
    world->WorldType = EWorldType::PIE;
    auto& context = GEngine->CreateNewWorldContext(EWorldType::PIE);
    context.PIEInstance = rate;
    context.SetCurrentWorld(world);
    if (!world->bIsWorldInitialized)
        world->InitWorld(UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false));
    ON_SCOPE_EXIT
    {
        FlushRenderingCommands();
        world->DestroyWorld(false);
        GEngine->DestroyWorldContext(world);
    };
    world->UpdateWorldComponents(true, false);
    world->InitializeActorsForPlay(FURL());
    // A ribbon starts only where a player has a camera.
    auto* viewer = world->SpawnActor<APlayerController>();
    const auto camera = TActorIterator<ACameraActor>(world);
    if (!test.TestTrue(TEXT("a player and the level's camera"), viewer && viewer->PlayerCameraManager && camera)) return false;
    viewer->SetViewTarget(*camera);
    FMinimalViewInfo seen;
    seen.Location = camera->GetActorLocation();
    seen.Rotation = camera->GetActorRotation();
    viewer->PlayerCameraManager->SetCameraCachePOV(seen);
    world->GetWorldSettings()->NotifyBeginPlay();

    const auto figure = TActorIterator<ASkeletalMeshActor>(world);
    const auto stage = TActorIterator<ALevelSequenceActor>(world);
    auto* show = stage ? stage->GetSequencePlayer() : nullptr;
    if (!test.TestTrue(TEXT("the figure and its show, which plays by itself"), figure && show && show->IsPlaying())) return false;
    auto* body = figure->GetSkeletalMeshComponent();
    const auto bone = [&](const FName& name) { return body->GetSocketLocation(name); };
    const UStaticMeshComponent* sword = nullptr;
    for (const auto& child : body->GetAttachChildren())
        if (child && child->GetAttachSocketName() == table.Hand) sword = Cast<UStaticMeshComponent>(child);
    if (!test.TestTrue(TEXT("the sword in the hand"), sword && sword->GetStaticMesh())) return false;
    const auto blade = sword->GetStaticMesh()->GetBoundingBox();
    const auto tipInHand = body->GetSocketTransform(table.Hand).InverseTransformPosition(bone(table.Tip));
    test.TestTrue(TEXT("the sword ends at the bone of its tip"), blade.ExpandBy(1).IsInside(tipInHand) && !blade.ExpandBy(-1).IsInside(tipInHand)
        && FMath::Abs(blade.GetSize().GetMax() - tipInHand.Size()) < 25);

    const auto name = [&](const FString& what) { return FString::Printf(TEXT("%d frames a second, %s"), rate, *what); };
    struct FDust { double Time; FVector Place; double Size; double Beside[2]; };
    TArray<FDust> landed;
    TArray<TPair<double, double>> cuts;
    TSet<TWeakObjectPtr<ULiberaEffectComponent>> known;
    TSet<uint64> particles;
    const ULiberaEffectComponent* trail = nullptr; // of the running range
    auto wrong = 0;
    auto worst = 0.0, tilt = 0.0, before = 0.0;
    for (auto frame = 0; frame < 1000; ++frame)
    {
        ++GFrameCounter;
        world->Tick(LEVELTICK_All, 1.0f / rate);
        world->SendAllEndOfFrameUpdates();
        const auto now = show->GetCurrentTime().AsSeconds();
        if (now < before) break;
        before = now;
        const auto tip = bone(table.Tip);
        const auto along = (tip - bone(table.Hand)).GetSafeNormal();
        const ULiberaEffectComponent* cutting = nullptr;
        for (TActorIterator<AActor> actor(world); actor; ++actor)
        {
            TInlineComponentArray<ULiberaEffectComponent*> effects(*actor);
            for (auto* effect : effects)
            {
                auto seenBefore = false;
                known.Add(effect, &seenBefore);
                const auto isTrail = effect->Package && effect->Package->GetName() == TEXT("FX_SwordTrail");
                if (!isTrail)
                {
                    if (seenBefore) continue;
                    const auto place = effect->GetComponentLocation();
                    const auto beside = [&](const TCHAR* foot, const TCHAR* toes) { return FVector::Dist2D((bone(foot) + bone(toes)) / 2, place); };
                    landed.Add({now, place, effect->GetComponentScale().X, {beside(TEXT("foot_r"), TEXT("toes_r")), beside(TEXT("foot_l"), TEXT("toes_l"))}});
                    continue;
                }
                ULiberaSpawnableComponent* playback = nullptr; // the trail before may still be there
                TInlineComponentArray<ULiberaSpawnableComponent*> playbacks(*actor);
                for (auto* each : playbacks)
                    if (each->PlacementSource == effect) playback = each;
                liberafx::CpuParticleSnapshot snapshots[64];
                SIZE_T count = 0;
                if (playback) playback->ReadCpuParticleBatch(FGuid(), 0, TrailParticles, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count);
                if (!seenBefore)
                {
                    particles.Reset();
                    trail = effect;
                    cuts.Emplace(now, -1);
                }
                if (effect != trail) continue; // the end of the cut before
                auto born = 0;
                for (SIZE_T index = 0; index < count; ++index)
                {
                    const auto& particle = snapshots[index];
                    auto old = false;
                    particles.Add(particle.id, &old);
                    if (old) continue;
                    ++born;
                    // Effect space is metres with Z ahead: Unreal's X, Y, Z are its Z, X, Y.
                    worst = FMath::Max(worst, FVector::Dist(playback->EffectOriginHost() + FVector(particle.position[2], particle.position[0], particle.position[1]) * 100, tip - along * kLbHalfBlade));
                    const auto direction = FVector(particle.color[2], particle.color[0], particle.color[1]).GetSafeNormal();
                    tilt = FMath::Max(tilt, FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(direction | along, -1.0, 1.0))));
                }
                if (effect->GetState() == ELiberaEffectState::Playing)
                {
                    cutting = effect;
                    wrong += born != 1;
                }
                else wrong += born != 0;
            }
        }
        if (!cuts.IsEmpty() && cuts.Last().Value < 0 && !cutting) cuts.Last().Value = now;
    }

    test.AddInfo(name(FString::Printf(TEXT("%d landings, %d cuts; particles at most %.1f mm from the middle of the blade and %.1f degrees beside it"),
        landed.Num(), cuts.Num(), worst * 10, tilt)));
    const auto step = 1.0 / rate + 0.001;
    test.TestTrue(name(TEXT("one round")), FMath::Abs(before - table.Length) < 0.05);
    test.TestEqual(name(TEXT("dust so many times")), landed.Num(), expected.Landings.Num());
    for (auto index = 0; index < FMath::Min(landed.Num(), expected.Landings.Num()); ++index)
    {
        const auto& is = landed[index];
        const auto& should = expected.Landings[index];
        const auto what = [&](const TCHAR* part) { return name(FString::Printf(TEXT("landing %d at %.3f s: %s"), index, should.Time, part)); };
        test.TestTrue(what(*FString::Printf(TEXT("dust at %.3f s"), is.Time)), is.Time >= should.Time - 0.001 && is.Time <= should.Time + step);
        test.TestTrue(what(*FString::Printf(TEXT("%.1f cm beside the foot"), is.Beside[should.bLeft])),
            is.Beside[should.bLeft] < kLbBesideFoot && is.Beside[should.bLeft] < is.Beside[!should.bLeft]);
        auto next = 1; // how far the figure has come
        while (next < table.Way.Num() - 1 && table.Way[next].Key <= is.Time) ++next;
        const auto& [from, start] = table.Way[next - 1];
        const auto& [to, end] = table.Way[next];
        const auto there = should.Place + FVector(0, FMath::Lerp(start, end, (is.Time - from) / (to - from)), 0);
        test.TestTrue(what(*FString::Printf(TEXT("dust at %s, not at %s"), *is.Place.ToString(), *there.ToString())), FVector::Dist(is.Place, there) < 1);
        test.TestEqual(what(TEXT("size")), is.Size, should.Size, 0.001);
    }
    test.TestEqual(name(TEXT("trails")), cuts.Num(), expected.Cuts.Num());
    for (auto index = 0; index < FMath::Min(cuts.Num(), expected.Cuts.Num()); ++index)
    {
        const auto& [from, to] = expected.Cuts[index];
        test.TestTrue(name(FString::Printf(TEXT("cut %d from %.2f to %.2f s: %.3f to %.3f s"), index, from, to, cuts[index].Key, cuts[index].Value)),
            cuts[index].Key >= from - 0.001 && cuts[index].Key <= from + step && cuts[index].Value >= to - 0.001 && cuts[index].Value <= to + step);
    }
    test.TestEqual(name(TEXT("frames of a cut without exactly one birth, or births outside")), wrong, 0);
    test.TestTrue(name(TEXT("the trail lies on the blade")), worst < 1 && tilt < 1);
    return !test.HasAnyErrors();
}
}

bool FLiberaClipSampleShippedTest::RunTest(const FString&)
{
    using namespace LiberaClipSampleTests_detail;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaReferenceFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaReferenceFixtures"));
    FLiberaHumanoidTable table;
    if (!TestTrue(TEXT("Read Humanoid.glb"), table.Read(FPaths::Combine(directory, TEXT("Humanoid.glb"))))) return false;
    const auto expected = expect(table);
    TestTrue(TEXT("the show has landings and cuts"), expected.Landings.Num() == 9 && expected.Cuts.Num() == 3);
    for (const auto rate : {60, 30, 47}) play(*this, table, expected, rate);
    return !HasAnyErrors();
}
#endif
