#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaFinishTestListener.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "UObject/StrongObjectPtr.h"

// #574 (docs/design/playback-object.md §3 and §4), in real frames of a game world: the events come after the advance and before the
// picture of the same frame; a handler may do anything; and the game may call an effect while a task advances it, or end the level then.
// playback-pair.lfxp sends two Signals in its first frame and never ends; CpuFountain-100.lfxp draws.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPlaybackFrameTest, "Libera.Runtime.PlaybackFrame",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaPlaybackFrameTest
{
constexpr auto kLbStep = 1.0f / 60;
constexpr auto kLbOk = ELiberaRuntimeResult::Ok;

// The game's code in the last group of the frame, when the task has the effects.
struct FLastTick : FTickFunction
{
    TFunction<void()> Call;
    virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&) override
    {
        if (Call) Call();
    }
    virtual FString DiagnosticMessage() override { return TEXT("LiberaPlaybackFrameTest::FLastTick"); }
};

struct FScene
{
    FAutomationTestBase& Test;
    UWorld* World = nullptr;
    FLastTick Last;
    TArray<TStrongObjectPtr<ULiberaFinishTestListener>> Ears;
    TArray<FString> Heard;

    explicit FScene(FAutomationTestBase& test) : Test(test)
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->InitializeActorsForPlay(FURL());
        World->GetWorldSettings()->NotifyBeginPlay();
        Last.TickGroup = Last.EndTickGroup = TG_LastDemotable;
        Last.bCanEverTick = Last.bStartWithTickEnabled = true;
        Last.RegisterTickFunction(World->PersistentLevel);
    }
    ~FScene() { End(); }
    void End()
    {
        if (!World) return;
        if (Last.IsTickFunctionRegistered()) Last.UnRegisterTickFunction();
        LiberaTestWorld::Destroy(World);
        GEngine->DestroyWorldContext(World);
        World = nullptr;
        FlushRenderingCommands();
    }
    void Frames(int32 count = 1)
    {
        for (auto frame = 0; frame < count; ++frame)
        {
            ++GFrameCounter; // a tick function runs once per engine frame
            World->Tick(LEVELTICK_All, kLbStep);
            World->SendAllEndOfFrameUpdates();
        }
    }
    ULiberaEffectComponent* Place(ULiberaSpawnableAsset* asset, const TCHAR* name, TFunction<void(const FString&)> then = nullptr)
    {
        auto* actor = World->SpawnActor<AActor>();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->SetAutoActivate(false);
        effect->Package = asset;
        actor->SetRootComponent(effect);
        effect->RegisterComponent();
        auto* ear = Ears.Emplace_GetRef(NewObject<ULiberaFinishTestListener>()).Get();
        ear->OnAnySignal = [this, name = FString(name), then](const FLiberaGameIoEvent& event)
        {
            Heard.Add(name + TEXT(" ") + event.Name);
            if (then) then(event.Name);
        };
        ear->OnAnyEnd = [this, name = FString(name), then](ELiberaFinishReason)
        {
            Heard.Add(name + TEXT(" finished"));
            if (then) then(TEXT("finished"));
        };
        effect->OnSignal.AddDynamic(ear, &ULiberaFinishTestListener::Hear);
        effect->OnFinished.AddDynamic(ear, &ULiberaFinishTestListener::HearEnd);
        return effect;
    }
    bool Play(ULiberaEffectComponent* effect)
    {
        return Test.TestEqual(*FString::Printf(TEXT("Play %s"), *effect->LastError), effect->Play(), kLbOk);
    }
    void HeardAre(const TCHAR* what, const TCHAR* expected)
    {
        Test.TestEqual(what, FString::Join(Heard, TEXT(", ")), FString(expected));
        Heard.Reset();
    }
};

static int32 Primitives(ULiberaEffectComponent& effect)
{
    auto found = TArray<FLiberaNativePrimitiveSortInfo>{};
    if (auto* playback = effect.GetOwner()->FindComponentByClass<ULiberaSpawnableComponent>()) playback->GetNativePrimitiveSortInfo(found);
    return found.Num();
}

// The handler of one effect moves a mesh and stops another effect: the scene of that frame has both.
static void ReachesThePicture(FAutomationTestBase& test, ULiberaSpawnableAsset* pair, ULiberaSpawnableAsset* fountain)
{
    auto scene = FScene(test);
    auto* actor = scene.World->SpawnActor<AActor>();
    auto* box = NewObject<UStaticMeshComponent>(actor);
    box->SetMobility(EComponentMobility::Movable);
    box->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    actor->SetRootComponent(box);
    box->RegisterComponent();
    auto* drawn = scene.Place(fountain, TEXT("drawn"));
    if (!scene.Play(drawn)) return;
    scene.Frames(30);
    test.TestTrue(TEXT("The first effect is drawn"), Primitives(*drawn) > 0);
    auto* second = scene.Place(pair, TEXT("second"), [&](const FString& name)
    {
        if (name != TEXT("born")) return;
        drawn->Stop();
        box->SetWorldLocation(FVector(100, 200, 300));
    });
    if (!scene.Play(second)) return;
    scene.Frames();
    FlushRenderingCommands();
    scene.HeardAre(TEXT("The handler came in this frame, and the end that it made"), TEXT("second born, second heard, drawn finished"));
    test.TestEqual(TEXT("The effect that the handler stopped is not in the scene"), Primitives(*drawn), 0);
    // The components that the handler changed went to the renderer with this frame, not with the next one.
    test.TestTrue(TEXT("The mesh that the handler moved is sent in this frame"), !box->IsRenderTransformDirty() &&
        box->Bounds.Origin.Equals(FVector(100, 200, 300), 1));
}

// Calls of the game between the start of the task and the end of the frame: they wait for it, and no handler runs inside them.
static void CallsWhileItAdvances(FAutomationTestBase& test, ULiberaSpawnableAsset* pair, ULiberaSpawnableAsset* loop)
{
    for (const auto* call : {TEXT("stop"), TEXT("restart"), TEXT("signal"), TEXT("destroy")})
    {
        auto scene = FScene(test);
        const auto name = [&](const TCHAR* what) { return FString::Printf(TEXT("%s: %s"), call, what); };
        auto* called = scene.Place(FCString::Strcmp(call, TEXT("signal")) == 0 ? loop : pair, TEXT("called")); // the pair takes no Signal
        auto* other = scene.Place(pair, TEXT("other"));
        if (!scene.Play(called) || !scene.Play(other)) return;
        scene.Frames(12); // the advance starts early only after a few frames
        scene.Heard.Reset();
        const auto time = other->GetEffectTime();
        auto running = false, silent = false;
        auto result = ELiberaRuntimeResult::NotReady;
        scene.Last.Call = [&]
        {
            running = other->GetEffectTime() == time; // the frame has begun, and the game does not have it yet
            const auto is = [&](const TCHAR* which) { return FCString::Strcmp(call, which) == 0; };
            result = kLbOk;
            if (is(TEXT("stop"))) result = called->Stop();
            else if (is(TEXT("restart"))) result = called->Restart();
            else if (is(TEXT("signal"))) result = called->SendSignal(FString(TEXT("Go")));
            else called->GetOwner()->Destroy();
            silent = scene.Heard.IsEmpty();
        };
        scene.Frames();
        scene.Last.Call = nullptr;
        test.TestTrue(name(TEXT("the call came before the end of the frame")), running);
        test.TestTrue(name(TEXT("it is taken, and no handler runs inside it")), result == kLbOk && silent);
        test.TestEqual(name(TEXT("the other effect has its frame, once")), other->GetEffectTime(), time + kLbStep, 1e-4);
        scene.Frames(2);
        test.TestEqual(name(TEXT("and goes on")), other->GetEffectTime(), time + 3 * kLbStep, 1e-4);
        const auto stopped = FCString::Strcmp(call, TEXT("stop")) == 0, restarted = FCString::Strcmp(call, TEXT("restart")) == 0;
        scene.HeardAre(*name(TEXT("what the game heard")), stopped ? TEXT("called finished") :
            restarted ? TEXT("called finished, called born, called heard") : FCString::Strcmp(call, TEXT("signal")) == 0 ? TEXT("called heard") : TEXT(""));
    }
}

// The level goes while the task has its effects, and in a handler. Nothing is told after it.
static void TheLevelGoes(FAutomationTestBase& test, ULiberaSpawnableAsset* pair)
{
    {
        auto scene = FScene(test);
        auto* effect = scene.Place(pair, TEXT("effect"));
        if (!scene.Play(effect)) return;
        scene.World->bInTick = true; // the frame of a running game, without its end
        effect->TickComponent(kLbStep, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(scene.World, LEVELTICK_All, kLbStep);
        scene.World->bInTick = false;
        test.TestEqual(TEXT("The frame is with the task"), static_cast<double>(effect->GetEffectTime()), 0.0);
        scene.End();
        scene.HeardAre(TEXT("A level that goes takes the events of its effects"), TEXT(""));
    }
    auto scene = FScene(test);
    auto* first = scene.Place(pair, TEXT("first"), [&](const FString& name) { if (name == TEXT("born")) scene.End(); });
    auto* second = scene.Place(pair, TEXT("second"));
    if (!scene.Play(first) || !scene.Play(second)) return;
    for (auto* effect : {first, second}) effect->TickComponent(kLbStep, LEVELTICK_All, &effect->PrimaryComponentTick);
    FWorldDelegates::OnWorldPostActorTick.Broadcast(scene.World, LEVELTICK_All, kLbStep);
    scene.HeardAre(TEXT("Also in a handler"), TEXT("first born"));
}
}

bool FLiberaPlaybackFrameTest::RunTest(const FString&)
{
    using namespace LiberaPlaybackFrameTest;
    FString playback, batch;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFixedStepFixtures="), playback)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFixedStepFixtures"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaThreadFixture="), batch)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaThreadFixture"));
    const auto read = [&](const FString& file)
    {
        TArray<uint8> bytes;
        auto asset = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
        TestTrue(*(TEXT("Read ") + file), FFileHelper::LoadFileToArray(bytes, *file) && asset->SetPackageBytes(bytes) == kLbOk);
        return asset;
    };
    const auto pair = read(FPaths::Combine(playback, TEXT("playback-pair.lfxp")));
    const auto loop = read(FPaths::Combine(playback, TEXT("playback-loop.lfxp")));
    const auto fountain = read(FPaths::Combine(batch, TEXT("CpuFountain-100.lfxp")));
    if (HasAnyErrors()) return false;
    ReachesThePicture(*this, pair.Get(), fountain.Get());
    CallsWhileItAdvances(*this, pair.Get(), loop.Get());
    TheLevelGoes(*this, pair.Get());
    return !HasAnyErrors();
}
#endif
