#include "LiberaTestDebugger.h"
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaFinishTestListener.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaProjectFactory.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

// #440: the host belongs to the debugger's worker while a frame is stopped in the debugger. A resume in that time must not
// touch it, and what the game sent in the pause must still pass by unheard, as without a debugger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPackageDebuggerResumeTest, "Libera.Runtime.Debugger.Resume",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPackageDebuggerResumeTest::RunTest(const FString&)
{
    auto directory = FString{};
    auto bytes = TArray<uint8>{};
    auto json = TArray<uint8>{}, list = TArray<uint8>{};
    auto error = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), directory)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    directory = FPaths::GetPath(directory);
    if (!TestTrue(TEXT("Read the effect and the list of globals"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("GlobalSignals.lfxp"))) &&
        FFileHelper::LoadFileToArray(json, *FPaths::Combine(directory, TEXT("GlobalSignals.lfxsettings"))) && ConvertLiberaGlobals(json, list, error)))
        return false;
    constexpr auto ok = ELiberaRuntimeResult::Ok;
    constexpr auto step = 1.0f / 60;
    const auto id = [](uint32 first) { return FLiberaGlobalId(FGuid(first << 24 | 0xb2c3d4, 0xe5f64789, 0x8abcdef0, 0x12345678)); };
    const auto hit = id(0x22);
    auto controller = LiberaTestDebugger::FController(bytes);
    if (!TestTrue(TEXT("Open private in-process test controller"), controller.Pipe != INVALID_HANDLE_VALUE)) return false;

    auto* game = NewObject<UGameInstance>(GEngine);
    game->AddToRoot();
    game->Init();
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    world->SetGameInstance(game);
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); game->Shutdown(); game->RemoveFromRoot(); };
    auto* globals = ULiberaGlobals::Get(world);
    if (!TestTrue(TEXT("The game's globals"), globals && globals->SetList(list) == ok)) return false;
    auto* actor = world->SpawnActor<AActor>();
    auto* asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Load package asset"), asset->SetPackageBytes(bytes), ok)) return false;
    auto* component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    auto booms = TArray<double>{};
    const auto listener = TStrongObjectPtr<ULiberaFinishTestListener>(NewObject<ULiberaFinishTestListener>(game));
    listener->OnAnySignal = [&booms](const FLiberaGameIoEvent& event) { booms.Append(event.Values); };
    auto handler = FLiberaSignalHandler{};
    handler.BindUFunction(listener.Get(), GET_FUNCTION_NAME_CHECKED(ULiberaFinishTestListener, Hear));
    globals->BindSignal(id(0x31), handler); // Boom answers Hit with its number
    if (!TestEqual(TEXT("Play"), component->Play(), ok)) return false;
    const auto tick = [&]
    {
        component->TickComponent(step, LEVELTICK_All, &component->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, step);
        FWorldDelegates::OnWorldTickEnd.Broadcast(world, LEVELTICK_All, step);
    };
    // One frame of the debugger: the tick that hands it to the worker, and those that wait for it.
    const auto frame = [&] {
        tick();
        return controller.Until([&] { if (component->GetPlay()->HasPendingDebugWork()) tick(); return !component->GetPlay()->HasPendingDebugWork(); });
    };

    tick(); // it has played with its world before the debugger comes (before the first frame: --playback-table)

    controller.Restart();
    if (!TestEqual(TEXT("Attach"), component->AttachPackageDebugger(component->GetPackageDebuggerGeneration(), FGuid{}, 0, controller.Invitation), ok) ||
        !TestTrue(TEXT("Connect"), controller.Connect() && controller.Exchange(1) && controller.Frame[5] == 0))
        return false;
    globals->SendSignalFloat(hit, 1);
    TestTrue(TEXT("Frames with the debugger"), frame() && frame());
    TestTrue(TEXT("It hears the game"), booms == TArray<double>{1});

    controller.Restart();
    if (!TestTrue(TEXT("Arm Pause"), controller.Exchange(4) && controller.Frame[5] == 0)) return false;
    tick();
    if (!TestTrue(TEXT("The frame stands in the debugger"), controller.Paused() && component->GetPlay()->HasPendingDebugWork())) return false;
    component->SetPaused(true);
    globals->SendSignalFloat(hit, 2);
    TestEqual(TEXT("Resume while the worker has the effect"), component->SetPaused(false), ok);
    TestTrue(TEXT("It still stands"), component->GetPlay()->HasPendingDebugWork());
    const auto pictures = component->GetPlay()->PicturesMade;
    world->SendAllEndOfFrameUpdates();
    TestEqual(TEXT("The end of the frame does not touch what the worker has"), component->GetPlay()->PicturesMade, pictures);
    controller.Restart();
    TestTrue(TEXT("Go on"), controller.Exchange(6) && controller.Frame[5] == 0);
    TestTrue(TEXT("The frame ends"), controller.Until([&] { tick(); return !component->GetPlay()->HasPendingDebugWork(); }));
    world->SendAllEndOfFrameUpdates();
    TestTrue(TEXT("What the worker did is drawn with the frame"), component->GetPlay()->PicturesMade > pictures);
    TestTrue(TEXT("More frames"), frame() && frame());
    TestTrue(TEXT("What was sent in the pause is not heard after it"), booms == TArray<double>{1});
    globals->SendSignalFloat(hit, 3);
    TestTrue(TEXT("Frames after the pause"), frame() && frame());
    TestTrue(TEXT("What is sent after it is"), booms == TArray<double>{1, 3});
    component->DestroyComponent();
    return true;
}
#endif
