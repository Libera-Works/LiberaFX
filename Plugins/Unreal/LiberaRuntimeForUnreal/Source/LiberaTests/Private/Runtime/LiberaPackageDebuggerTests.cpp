#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "Components/LiberaHostAccess.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestDebugger.h"
#include "LiberaTestWorld.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPackageDebuggerWorkerTest, "Libera.Runtime.Debugger.PackageWorker",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPackageDebuggerWorkerTest::RunTest(const FString&)
{
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaDebuggerFixture="), directory) || FPaths::IsRelative(directory))
    {
        AddError(TEXT("Supply -LiberaDebuggerFixture=<absolute authored lifecycle fixture directory>."));
        return false;
    }
    auto bytes = TArray<uint8>{};
    auto ids = TArray<uint8>{};
    if (!TestTrue(TEXT("Load authored package and scope identities"),
        FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("ForceCurrent.lfxp"))) &&
        FFileHelper::LoadFileToArray(ids, *FPaths::Combine(directory, TEXT("ForceCurrent.ids"))) && ids.Num() == 48))
        return false;
    auto id = [&ids](int32 offset) {
        auto word = [&ids](int32 i) {
            return (uint32{ids[i]} << 24) | (uint32{ids[i + 1]} << 16) |
                (uint32{ids[i + 2]} << 8) | uint32{ids[i + 3]};
        };
        return FGuid(word(offset), word(offset + 4), word(offset + 8), word(offset + 12));
    };

    auto controller = LiberaTestDebugger::FController(bytes);
    if (!TestTrue(TEXT("Open private in-process test controller"), controller.Pipe != INVALID_HANDLE_VALUE)) return false;
    auto* pipe = controller.Pipe;
    const auto& frame = controller.Frame;
    auto exchange = [&controller](uint8 operation) { return controller.Exchange(operation); };
    auto decode = [&frame](int32 offset) {
        auto value = uint64{};
        for (auto i = 0u; i < 8; ++i) value |= uint64{frame[offset + i]} << (8 * i);
        return value;
    };

    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT { LiberaTestWorld::Destroy(world); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("Debugger test owner"), actor)) return false;
    auto* asset = NewObject<ULiberaSpawnableAsset>(actor);
    if (!TestEqual(TEXT("Load package asset"), asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto* component = NewObject<ULiberaEffectComponent>(actor);
    component->bAutoPlay = false;
    component->Package = asset;
    actor->AddInstanceComponent(component);
    component->RegisterComponent();
    const auto* play = component->GetPlay(); // also asked after the component is destroyed
    const auto refused = [&](const TCHAR* when, ELiberaRuntimeResult why) // every way to the host gives the same answer
    {
        auto value = FVector4{};
        auto width = int32{};
        auto count = uint32{};
        for (const auto& host : {play->AccessHost(), play->AccessHost(id(0), 1)})
            TestTrue(FString::Printf(TEXT("%s: no access to the host"), when), !host && host.Result == why);
        TestEqual(FString::Printf(TEXT("%s: a value of the effect"), when), component->ReadRootValue(id(16), value, width), why);
        TestEqual(FString::Printf(TEXT("%s: a value of the child"), when), component->ReadChildValue(id(0), 1, id(16), value, width), why);
        TestEqual(FString::Printf(TEXT("%s: the particles"), when), play->ReadCpuParticleCount(id(16), count), why);
        // #647: without a play it is a setting for the next one
        TestEqual(FString::Printf(TEXT("%s: the interpolation"), when), component->SetRenderInterpolation(true), why == ELiberaRuntimeResult::NotReady ? ELiberaRuntimeResult::Ok : why);
        TestEqual(FString::Printf(TEXT("%s: the blend"), when), play->ReadRenderBlend(), -1.0f);
    };
    refused(TEXT("Before Play"), ELiberaRuntimeResult::NotReady);
    if (!TestEqual(TEXT("OnStart creates the only child"), component->Play(), ELiberaRuntimeResult::Ok)) return false;
    constexpr auto firstChild = int64{1}; // This fixture starts one child in a new host.
    {
        const auto effect = play->AccessHost(), child = play->AccessHost(id(0), firstChild);
        TestTrue(TEXT("The effect and its child have one host"), effect && effect.Host == child.Host && !effect.Container() && child.Container());
        TestEqual(TEXT("A group without an instance is refused"), play->AccessHost(id(0), 0).Result, ELiberaRuntimeResult::InvalidArgument);
        TestEqual(TEXT("An instance without a group is refused"), play->AccessHost(FGuid(), firstChild).Result, ELiberaRuntimeResult::InvalidArgument);
        auto value = FVector4{};
        auto width = int32{};
        TestEqual(TEXT("A child that does not live has no values"), component->ReadChildValue(id(0), 99, id(16), value, width), ELiberaRuntimeResult::InvalidHandle);
    }
    auto generation = component->GetPackageDebuggerGeneration();
    controller.Restart();
    if (!TestEqual(TEXT("Attach exact child on game thread"),
            component->AttachPackageDebugger(generation, id(0), firstChild, controller.Invitation), ELiberaRuntimeResult::Ok) ||
        !TestTrue(TEXT("Connect and report scope"), controller.Connect() && exchange(1) && frame[5] == 0 &&
            decode(2424) == static_cast<uint64>(generation) && decode(2432) == firstChild &&
            FMemory::Memcmp(frame.data() + 2440, ids.GetData(), 16) == 0) ||
        !TestTrue(TEXT("Arm Pause"), exchange(4) && frame[5] == 0) ||
        !TestEqual(TEXT("Queue authored child notification"), component->NotifyChildEndRequest(id(0), firstChild, id(16)),
            ELiberaRuntimeResult::Ok) ||
        !TestTrue(TEXT("Worker paused before the exact Force node"), controller.Paused() &&
            FMemory::Memcmp(frame.data() + 16, ids.GetData() + 16, 16) == 0))
        return false;

    auto draws = component->GetRenderObjectCount();
    auto start = FPlatformTime::Seconds();
    component->TickComponent(.016f, LEVELTICK_All, nullptr);
    TestEqual(TEXT("Conflicting mutation reports Busy"), component->ForceTerminateChild(id(0), firstChild), ELiberaRuntimeResult::Busy);
    refused(TEXT("While the debugger holds the effect"), ELiberaRuntimeResult::Busy);
    TestEqual(TEXT("Paused snapshot stays visible"), component->GetRenderObjectCount(), draws);
    TestTrue(TEXT("Game-thread tick under one second while worker remains paused"),
        FPlatformTime::Seconds() - start < 1 && exchange(0) && frame[4] == 2);
    start = FPlatformTime::Seconds();
    component->DestroyComponent(); // The private controller stays open until teardown returns.
    refused(TEXT("After the component is destroyed"), ELiberaRuntimeResult::NotReady);
    auto count = DWORD{};
    auto closed = !PeekNamedPipe(pipe, nullptr, 0, nullptr, &count, nullptr) &&
        (GetLastError() == ERROR_BROKEN_PIPE || GetLastError() == ERROR_PIPE_NOT_CONNECTED);
    return TestTrue(TEXT("Destroy releases and joins paused worker under two seconds"),
        FPlatformTime::Seconds() - start < 2) &&
        TestTrue(TEXT("Destroy closes the runtime side of the private controller"), closed);
}
#endif
