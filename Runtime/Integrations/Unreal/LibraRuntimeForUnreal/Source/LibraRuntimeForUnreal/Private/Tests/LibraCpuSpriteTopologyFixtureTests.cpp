#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "LibraCpuSpriteTopologyPackage.h"
#include "LibraSpawnableAsset.h"
#include "LibraSpawnableComponent.h"
#include "LibraEffectComponent.h"
#include "LibraCpuRibbonSceneRenderer.h"
#include "LibraSpawnableRenderState.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"

namespace {
bool ReplaceBytes(TArray<uint8>& bytes, const ANSICHAR* before, const ANSICHAR* after)
{
    const auto length = FCStringAnsi::Strlen(before);
    if (length != FCStringAnsi::Strlen(after))
    {
        return false;
    }
    for (auto index = 0; index + length <= bytes.Num(); ++index)
    {
        if (FMemory::Memcmp(bytes.GetData() + index, before, length) == 0)
        {
            FMemory::Memcpy(bytes.GetData() + index, after, length);
            return true;
        }
    }
    return false;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuSpriteTopologyFixtureTest,
    "Libra.Runtime.Private.CpuSpriteTopologyFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuSpriteTopologyFixtureTest::RunTest(const FString&)
{
    auto packagePath = FString{}, materialPath = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuSpriteTopologyFixtureAsset="), packagePath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuSpriteTopologyMaterial="), materialPath))
    {
        AddWarning(TEXT("SKIPPED: supply an isolated LFSA16 fixture asset and compatible Sprite material."));
        return true;
    }
    auto* original = LoadObject<ULibraSpawnableAsset>(nullptr, *packagePath);
    auto* material = LoadObject<UMaterialInterface>(nullptr, *materialPath);
    if (!TestNotNull(TEXT("Imported fixture asset"), original) ||
        !TestNotNull(TEXT("Sprite material"), material) || !GEngine)
    {
        return false;
    }
    auto bytes = TArray<uint8>{};
    bytes.Append(original->GetPackageBytes().GetData(), original->GetPackageBytes().Num());
    auto parsed = liberafx::SpawnablePackage{};
    auto descriptor = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
    auto error = FString{};
    if (!TestTrue(TEXT("Strict scene and carrier accepted"),
        LibraReadCpuSpriteTopologyPackage(bytes, parsed, descriptor, error)))
    {
        return false;
    }
    // Locate the exact embedded CPU payload, not a guessed outer offset. Both
    // supported CPU payload versions store warmup at byte 48 of this header.
    int32 cpuOffset = INDEX_NONE;
    for (auto index = 0; index + static_cast<int64>(parsed.cpuPrograms.size()) <= bytes.Num(); ++index)
    {
        if (FMemory::Memcmp(bytes.GetData() + index, parsed.cpuPrograms.data(), parsed.cpuPrograms.size()) == 0)
        {
            if (!TestTrue(TEXT("CPU payload occurs exactly once"), cpuOffset == INDEX_NONE))
            {
                return false;
            }
            cpuOffset = index;
        }
    }
    if (!TestTrue(TEXT("Complete CPU payload found"), cpuOffset != INDEX_NONE && parsed.cpuPrograms.size() >= 56))
    {
        return false;
    }
    auto warmup = bytes;
    // 1.0, IEEE-754 little-endian. No other package field is changed.
    for (auto index = 0; index < 8; ++index)
    {
        warmup[cpuOffset + 48 + index] = index == 6 ? 0xf0 : index == 7 ? 0x3f : 0;
    }
    auto rejectedPackage = liberafx::SpawnablePackage{};
    auto rejectedDescriptor = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
    TestFalse(TEXT("CPU system warmup is rejected before playback"),
        LibraReadCpuSpriteTopologyPackage(warmup, rejectedPackage, rejectedDescriptor, error));
    auto external = bytes;
    const auto sectionOffset = external.Num() - 60;
    external.AddZeroed(48);
    external[sectionOffset + 4] = 2;
    external[sectionOffset + 60] = 1;
    external[sectionOffset + 76] = 2;
    external[sectionOffset + 92] = 3;
    for (auto index = 0; index < 4; ++index)
    {
        external[sectionOffset - 4 + index] = static_cast<uint8>(108u >> (8 * index));
    }
    for (auto index = 0; index < 8; ++index)
    {
        external[8 + index] = static_cast<uint8>(static_cast<uint64>(external.Num()) >> (8 * index));
    }
    TestTrue(TEXT("Core can recognize the private external carrier"),
        liberafx::topology::internal::parseCpuSpriteTopologyPackage(external.GetData(), external.Num(),
            rejectedPackage, rejectedDescriptor) == liberafx::Result::Ok);
    TestFalse(TEXT("External resources cannot enter the legacy UE white path"),
        LibraReadCpuSpriteTopologyPackage(external, rejectedPackage, rejectedDescriptor, error));
    TestTrue(TEXT("Factory and asset validation reject unapproved external carrier"),
        ULibraSpawnableAsset::ValidatePackageBuffer(external) != ELibraRuntimeResult::Ok);
    auto invalid = bytes;
    invalid[invalid.Num() - 60 + 24] ^= 1;
    TestFalse(TEXT("Scene/renderer identity mismatch rejected"),
        LibraReadCpuSpriteTopologyPackage(invalid, parsed, descriptor, error));
    invalid = bytes;
    if (TestTrue(TEXT("Fixture contains asset key"),
        ReplaceBytes(invalid, "\"assetPath\"", "\"blendMode\"")))
    {
        TestFalse(TEXT("Duplicate scene field rejected"),
            LibraReadCpuSpriteTopologyPackage(invalid, parsed, descriptor, error));
    }
    invalid = bytes;
    invalid.Pop();
    TestFalse(TEXT("Truncated envelope rejected"),
        LibraReadCpuSpriteTopologyPackage(invalid, parsed, descriptor, error));
    auto* asset = DuplicateObject<ULibraSpawnableAsset>(original, GetTransientPackage());
    if (!TestNotNull(TEXT("Transient fixture clone"), asset) ||
        !TestEqual(TEXT("Valid carrier imports"), asset->SetPackageBytes(bytes), ELibraRuntimeResult::Ok) ||
        !TestTrue(TEXT("Rejected reimport does not change bytes"),
            asset->SetPackageBytes(invalid) != ELibraRuntimeResult::Ok &&
            asset->GetPackageBytes().Num() == bytes.Num() &&
            FMemory::Memcmp(asset->GetPackageBytes().GetData(), bytes.GetData(), bytes.Num()) == 0))
    {
        return false;
    }
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated test world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = asset;
    effect->EffectCameraOverride = camera;
    auto binding = FLibraSpawnableAssetBinding{};
    binding.Identity = material->GetBlendMode() == BLEND_Additive
        ? TEXT("builtin:cpu-particle-additive") : TEXT("builtin:cpu-particle-alpha");
    if (!TestTrue(TEXT("Clear clone's optional material override"),
        asset->SetResourceOverride(binding.Identity, ELibraPackageResourceKind::Material, nullptr, error)))
    {
        return false;
    }
    binding.Asset = material;
    effect->AssetBindings.Add(binding);
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    {
        auto* sharedOwner = NewObject<ULibraSpawnableComponent>(actor);
        sharedOwner->bAutoPlay = false;
        sharedOwner->Package = asset;
        sharedOwner->EffectCameraOverride = camera;
        sharedOwner->AssetBindings.Add(binding);
        actor->AddInstanceComponent(sharedOwner);
        sharedOwner->RegisterComponent();
        auto sharedPackage = liberafx::SpawnablePackage{};
        auto sharedDescriptor = liberafx::topology::internal::CpuSpriteTopologyDescriptor{};
        if (!TestTrue(TEXT("Re-read the validated fixture for the shared boundary"),
            LibraReadCpuSpriteTopologyPackage(bytes, sharedPackage, sharedDescriptor, error)))
        {
            return false;
        }
        auto sprite = MakeUnique<FLibraSpawnableRenderState>(*sharedOwner);
        if (!TestTrue(TEXT("Prepare the existing root Sprite batch"),
            sprite->PreparePrivateCpuSpriteTopology(sharedPackage) && sprite->Spawn(FGuid{}, 0, 0, 0)))
        {
            return false;
        }
        TestFalse(TEXT("Shared Sprite staging is not admitted in an Editor build"),
            sprite->StagePrivateSharedCpuSprite(0, nullptr, 0, FGuid::NewGuid(), FMatrix::Identity, true));
        TestFalse(TEXT("A rejected Sprite stage cannot be published"),
            sprite->PublishPrivateSharedCpuSprite());
        TestEqual(TEXT("Rejected staging submits no Sprite primitive"), sprite->NativeDrawPrimitiveCount(), 0);
        TestTrue(TEXT("Create an unsupported additional root Sprite instance"),
            sprite->Spawn(FGuid{}, 1, 0, 0));
        auto options = liberafx::SpawnableHostOptions{};
        options.cpuTopologyJournal = true;
        options.cpuTopologyRequireCoordinator = true;
        options.cpuTopologyJournalCapacityPerSystem = 512;
        auto limits = liberafx::topology::CpuRibbonLimits{512, 768, 768, 1, 256, 512, 256, 1024, 3072};
        auto consumer = std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer>{};
        if (!TestTrue(TEXT("Create one shared CPU Host"),
            liberafx::topology::CpuRibbonCpuConsumer::create(
                MoveTemp(sharedPackage), options, 1, limits, 1, 1024, 3072, consumer) == liberafx::Result::Ok))
        {
            return false;
        }
        auto* spriteView = sprite.Get();
        auto shared = FLibraCpuRibbonSpriteConsumer{
            consumer, MakeUnique<FLibraCpuRibbonSceneRenderer>(), MoveTemp(sprite)};
        auto retryable = true;
        auto draw = liberafx::DrawCommand{};
        draw.material.value = 1;
        const auto status = shared.Advance(sharedDescriptor.systemId.data(), 1,
            liberafx::topology::RibbonMode::Single, {}, false, {}, draw, {}, 0, 0,
            FMatrix::Identity, true, retryable);
        TestTrue(TEXT("Missing Ribbon scene fails the shared frame"), status != liberafx::Result::Ok && !retryable);
        TestEqual(TEXT("Ribbon preparation failure retires every Sprite instance"), spriteView->DrawCount(), 0);
        auto ticket = std::uint64_t{};
        TestTrue(TEXT("Failure closes shared Host frame admission"),
            consumer->reserveDetachedCopy(0, ticket) != liberafx::Result::Ok);
        TestTrue(TEXT("Stopped shared boundary cannot validate a frame"),
            shared.ValidateCurrent() != liberafx::Result::Ok);

        auto stopPackage = liberafx::SpawnablePackage{};
        if (!TestTrue(TEXT("Re-read the fixture for a stop failure"),
            LibraReadCpuSpriteTopologyPackage(bytes, stopPackage, sharedDescriptor, error)))
        {
            return false;
        }
        auto stopSprite = MakeUnique<FLibraSpawnableRenderState>(*sharedOwner);
        auto stopConsumer = std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer>{};
        if (!TestTrue(TEXT("Prepare the independent stop fixture"),
            stopSprite->PreparePrivateCpuSpriteTopology(stopPackage) &&
            stopSprite->Spawn(FGuid{}, 0, 0, 0) &&
            liberafx::topology::CpuRibbonCpuConsumer::create(
                MoveTemp(stopPackage), options, 1, limits, 1, 1024, 3072, stopConsumer) == liberafx::Result::Ok))
        {
            return false;
        }
        auto reserved = std::uint64_t{};
        if (!TestTrue(TEXT("Reserve a pending detached frame"),
            stopConsumer->reserveDetachedCopy(0, reserved) == liberafx::Result::Ok))
        {
            return false;
        }
        auto* stopSpriteView = stopSprite.Get();
        auto stopShared = FLibraCpuRibbonSpriteConsumer{
            stopConsumer, MakeUnique<FLibraCpuRibbonSceneRenderer>(), MoveTemp(stopSprite)};
        TestTrue(TEXT("Busy Host stop is reported"), stopShared.Stop() == liberafx::Result::Busy);
        TestEqual(TEXT("Busy Host stop still retires Sprite"), stopSpriteView->DrawCount(), 0);
        TestTrue(TEXT("Closed admission permits abandoning the unused reservation"),
            stopConsumer->abandonFrame(reserved) == liberafx::Result::Ok);
        TestTrue(TEXT("Host stop can complete after the reservation is retired"),
            stopShared.Stop() == liberafx::Result::Ok);

        auto forcePackage = liberafx::SpawnablePackage{};
        if (!TestTrue(TEXT("Re-read the fixture for a force failure"),
            LibraReadCpuSpriteTopologyPackage(bytes, forcePackage, sharedDescriptor, error)))
        {
            return false;
        }
        auto forceSprite = MakeUnique<FLibraSpawnableRenderState>(*sharedOwner);
        auto forceConsumer = std::shared_ptr<liberafx::topology::CpuRibbonCpuConsumer>{};
        if (!TestTrue(TEXT("Prepare the independent force fixture"),
            forceSprite->PreparePrivateCpuSpriteTopology(forcePackage) &&
            forceSprite->Spawn(FGuid{}, 0, 0, 0) &&
            liberafx::topology::CpuRibbonCpuConsumer::create(
                MoveTemp(forcePackage), options, 1, limits, 1, 1024, 3072, forceConsumer) == liberafx::Result::Ok))
        {
            return false;
        }
        auto forceReserved = std::uint64_t{};
        if (!TestTrue(TEXT("Reserve a pending force frame"),
            forceConsumer->reserveDetachedCopy(0, forceReserved) == liberafx::Result::Ok))
        {
            return false;
        }
        auto* forceSpriteView = forceSprite.Get();
        auto forceShared = FLibraCpuRibbonSpriteConsumer{
            forceConsumer, MakeUnique<FLibraCpuRibbonSceneRenderer>(), MoveTemp(forceSprite)};
        TestTrue(TEXT("Busy Host force is reported"), forceShared.Stop(true) == liberafx::Result::Busy);
        TestEqual(TEXT("Busy Host force still retires Sprite"), forceSpriteView->DrawCount(), 0);
        TestTrue(TEXT("Force admission permits abandoning the unused reservation"),
            forceConsumer->abandonFrame(forceReserved) == liberafx::Result::Ok);
        TestTrue(TEXT("Host force can complete after the reservation is retired"),
            forceShared.Stop(true) == liberafx::Result::Ok);
        auto event = liberafx::SpawnableHostEvent{};
        auto serial = std::uint64_t{};
        auto available = false;
        TestTrue(TEXT("Shared force preserves the Host force event"),
            forceConsumer->peekHostEvent(event, serial, available) == liberafx::Result::Ok &&
            available && event.kind == liberafx::SpawnableHostEventKind::ForceTerminated);
        if (available)
        {
            TestTrue(TEXT("Shared force event is acknowledged"),
                forceConsumer->acknowledgeHostEvent(serial) == liberafx::Result::Ok);
        }
    }
    if (!TestEqual(TEXT("Private component starts"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    TestEqual(TEXT("One Host advances successfully"), effect->LastResult, ELibraRuntimeResult::Ok);
    TestTrue(TEXT("Host clock advances"), effect->TimeSeconds > 0);
    TestEqual(TEXT("Sprite is one logical render object"), effect->GetRenderObjectCount(), 1);
    TestEqual(TEXT("Game signal is explicitly unsupported"),
        effect->FireGameSignal(TEXT("unsupported")), ELibraRuntimeResult::UnsupportedBinary);
    effect->Stop();
    TestEqual(TEXT("Stop retires playback"), effect->LastResult, ELibraRuntimeResult::Ok);
    TestEqual(TEXT("Stop removes Sprite primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    if (!TestEqual(TEXT("Restart creates a new owner"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    effect->AssetBindings.Reset();
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Changed material binding fails closed"), effect->bIsPlaying);
    TestEqual(TEXT("Failure retires Sprite primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    effect->AssetBindings.Add(binding);
    if (!TestEqual(TEXT("Playback restarts after binding restored"), effect->Play(), ELibraRuntimeResult::Ok) ||
        !TestEqual(TEXT("Reimport replaces the source revision"), asset->SetPackageBytes(bytes), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    TestFalse(TEXT("Reimport retires the old playback"), effect->bIsPlaying);
    TestEqual(TEXT("Reimport retires Sprite primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    return true;
}

// This optional isolated fixture must produce a known multi-event operation.
// The ordered integer kinds are supplied independently of the runtime output.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraCpuSpriteTopologyBatchFixtureTest,
    "Libra.Runtime.Private.CpuSpriteTopologyBatchFixture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::RequiresUser |
    EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLibraCpuSpriteTopologyBatchFixtureTest::RunTest(const FString&)
{
    auto packagePath = FString{}, materialPath = FString{}, kindsText = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LibraCpuSpriteTopologyMultiEventFixtureAsset="), packagePath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuSpriteTopologyMaterial="), materialPath) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LibraCpuSpriteTopologyExpectedKinds="), kindsText))
    {
        AddWarning(TEXT("SKIPPED: supply isolated multi-event fixture, material and ordered expected kinds."));
        return true;
    }
    auto kindStrings = TArray<FString>{};
    kindsText.ParseIntoArray(kindStrings, TEXT(","), true);
    auto expected = TArray<int32>{};
    for (const auto& text : kindStrings)
    {
        if (text.Len() != 1 || text[0] < TCHAR('1') || text[0] > TCHAR('5'))
        {
            AddError(TEXT("Expected kinds must be comma-separated integers in 1..5."));
            return false;
        }
        expected.Add(text[0] - TCHAR('0'));
    }
    if (!TestTrue(TEXT("Fixture expects multiple ordered events"), expected.Num() >= 2))
    {
        return false;
    }
    auto* original = LoadObject<ULibraSpawnableAsset>(nullptr, *packagePath);
    auto* material = LoadObject<UMaterialInterface>(nullptr, *materialPath);
    if (!TestNotNull(TEXT("Multi-event package"), original) ||
        !TestNotNull(TEXT("Sprite material"), material) || !GEngine)
    {
        return false;
    }
    auto* asset = DuplicateObject<ULibraSpawnableAsset>(original, GetTransientPackage());
    auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
        .ShouldSimulatePhysics(false).SetTransactional(false);
    auto* world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated test world"), world))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
    ON_SCOPE_EXIT { world->DestroyWorld(false); GEngine->DestroyWorldContext(world); };
    auto* actor = world->SpawnActor<AActor>();
    auto* root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* camera = NewObject<UCameraComponent>(actor);
    camera->SetupAttachment(root);
    camera->RegisterComponent();
    auto* effect = NewObject<ULibraEffectComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = asset;
    effect->EffectCameraOverride = camera;
    auto binding = FLibraSpawnableAssetBinding{};
    binding.Identity = material->GetBlendMode() == BLEND_Additive
        ? TEXT("builtin:cpu-particle-additive") : TEXT("builtin:cpu-particle-alpha");
    binding.Asset = material;
    effect->AssetBindings.Add(binding);
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    TestEqual(TEXT("Experimental mode requires an explicit consumer"),
        effect->EnableExperimentalCpuSpriteEventBatches(nullptr), ELibraRuntimeResult::InvalidArgument);
    if (!TestEqual(TEXT("Register one explicit consumer"),
            effect->EnableExperimentalCpuSpriteEventBatches(actor), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    TestEqual(TEXT("A second consumer cannot replace the registered one"),
        effect->EnableExperimentalCpuSpriteEventBatches(camera), ELibraRuntimeResult::Busy);
    if (!TestEqual(TEXT("Start private profile"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    auto previousId = uint64{};
    auto found = false;
    for (auto frame = 0; frame < 120 && effect->bIsPlaying; ++frame)
    {
        if (!effect->HasPrivateCpuSpriteEventBatch())
        {
            effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
            if (!TestEqual(TEXT("Frame succeeds before consumer backpressure"),
                    effect->LastResult, ELibraRuntimeResult::Ok))
            {
                return false;
            }
        }
        if (!effect->HasPrivateCpuSpriteEventBatch())
        {
            continue;
        }
        auto batch = FLibraPrivateCpuSpriteEventBatch{};
        auto hasBatch = false;
        auto diagnosticStatus = ELibraCpuSpriteEventDiagnosticStatus::Empty;
        TestEqual(TEXT("Batch status can be polled"),
            effect->GetExperimentalCpuSpriteEventStatus(diagnosticStatus), ELibraRuntimeResult::Ok);
        TestTrue(TEXT("Entire batch is ready"),
            diagnosticStatus == ELibraCpuSpriteEventDiagnosticStatus::BatchReady);
        TestEqual(TEXT("A different consumer cannot take the batch"),
            effect->TakePrivateCpuSpriteEventBatch(camera, batch, hasBatch), ELibraRuntimeResult::InvalidArgument);
        const auto clock = effect->TimeSeconds;
        TestEqual(TEXT("Restart is blocked before Host mutation"), effect->Play(), ELibraRuntimeResult::Busy);
        TestEqual(TEXT("Package replacement is blocked"), effect->SetPackage(nullptr), ELibraRuntimeResult::Busy);
        TestEqual(TEXT("Force is blocked"), effect->ForceTerminate(), ELibraRuntimeResult::Busy);
        effect->Stop();
        TestEqual(TEXT("Stop is blocked"), effect->LastResult, ELibraRuntimeResult::Busy);
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        TestEqual(TEXT("Unaccepted batch prevents another advance"), effect->LastResult, ELibraRuntimeResult::Busy);
        TestEqual(TEXT("Backpressure freezes Host time"), effect->TimeSeconds, clock);
        effect->Pause();
        TestFalse(TEXT("Pause preserves pending batch without advancing"), effect->bIsPlaying);
        TestTrue(TEXT("Paused batch remains available"), effect->HasPrivateCpuSpriteEventBatch());
        auto diagnostic = FLibraCpuSpriteEventBatchDiagnostic{};
        if (!TestEqual(TEXT("Whole batch is transferred to registered consumer through game API"),
                effect->TakeExperimentalCpuSpriteEventBatch(actor, diagnostic, hasBatch), ELibraRuntimeResult::Ok) ||
            !TestTrue(TEXT("A batch was transferred"), hasBatch))
        {
            return false;
        }
        ++previousId;
        TestEqual(TEXT("Monotonic lossless batch ID"), diagnostic.BatchId, LexToString(previousId));
        TestFalse(TEXT("Host generation is present"), diagnostic.HostGeneration.IsEmpty());
        auto empty = FLibraPrivateCpuSpriteEventBatch{};
        hasBatch = true;
        TestEqual(TEXT("Second take is empty"), effect->TakePrivateCpuSpriteEventBatch(actor, empty, hasBatch),
            ELibraRuntimeResult::Ok);
        TestFalse(TEXT("No duplicate transfer"), hasBatch);
        TestEqual(TEXT("Resume continues the same owner after take"), effect->Play(false), ELibraRuntimeResult::Ok);
        if (diagnostic.Events.Num() >= 2)
        {
            TestEqual(TEXT("Complete operation event count"), diagnostic.Events.Num(), expected.Num());
            for (auto index = 0; index < FMath::Min(diagnostic.Events.Num(), expected.Num()); ++index)
            {
                TestEqual(TEXT("Host order preserved"), static_cast<int32>(diagnostic.Events[index].Kind), expected[index]);
            }
            found = true;
            break;
        }
    }
    TestTrue(TEXT("Fixture produced the expected multi-event operation"), found);
    effect->Stop();
    TestEqual(TEXT("Stop after acceptance succeeds"), effect->LastResult, ELibraRuntimeResult::Ok);
    if (effect->HasPrivateCpuSpriteEventBatch())
    {
        TestEqual(TEXT("Stop batch must be accepted before restart"), effect->Play(), ELibraRuntimeResult::Busy);
        auto stopBatch = FLibraPrivateCpuSpriteEventBatch{};
        auto available = false;
        TestEqual(TEXT("Stop batch is transferred in full"),
            effect->TakePrivateCpuSpriteEventBatch(actor, stopBatch, available), ELibraRuntimeResult::Ok);
        TestTrue(TEXT("Stop batch is available"), available);
        TestTrue(TEXT("Stop batch is identified"), stopBatch.Operation == ELibraPrivateCpuSpriteEventOperation::Stop);
        TestFalse(TEXT("Stop does not fabricate a topology epoch"), stopBatch.bHasTopologyEpoch);
    }
    effect->AbandonPrivateCpuSpriteEventBatch();
    effect->EventCapacity = 1;
    if (!TestEqual(TEXT("Register for bounded overflow case"),
        effect->ConfigurePrivateCpuSpriteEventConsumer(actor), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    auto overflowResult = effect->Play();
    for (auto frame = 0; frame < 120 && overflowResult == ELibraRuntimeResult::Ok && effect->bIsPlaying; ++frame)
    {
        if (effect->HasPrivateCpuSpriteEventBatch())
        {
            auto batch = FLibraPrivateCpuSpriteEventBatch{};
            auto available = false;
            if (effect->TakePrivateCpuSpriteEventBatch(actor, batch, available) != ELibraRuntimeResult::Ok)
            {
                AddError(TEXT("Could not drain earlier complete event batch."));
                return false;
            }
        }
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
        overflowResult = effect->LastResult;
    }
    TestTrue(TEXT("Insufficient Host event capacity is an explicit failure"),
        overflowResult != ELibraRuntimeResult::Ok && overflowResult != ELibraRuntimeResult::Busy);
    TestFalse(TEXT("Overflow publishes no partial batch"), effect->HasPrivateCpuSpriteEventBatch());
    TestEqual(TEXT("Overflow retires the Sprite primitive"), effect->GetNativeDrawPrimitiveCount(), 0);
    effect->AbandonPrivateCpuSpriteEventBatch();
    TestEqual(TEXT("Unacknowledged loss blocks restart"), effect->Play(), ELibraRuntimeResult::Busy);
    auto overflowStatus = ELibraCpuSpriteEventDiagnosticStatus::Empty;
    TestEqual(TEXT("Loss state remains pollable"),
        effect->GetExperimentalCpuSpriteEventStatus(overflowStatus), ELibraRuntimeResult::Ok);
    TestTrue(TEXT("Loss is not reported as an empty event queue"),
        overflowStatus == ELibraCpuSpriteEventDiagnosticStatus::LossPending);
    auto overflowLoss = FLibraCpuSpriteEventLossDiagnostic{};
    auto hasLoss = false;
    TestEqual(TEXT("Indeterminate loss is available to game code"),
        effect->TakeExperimentalCpuSpriteEventLoss(overflowLoss, hasLoss), ELibraRuntimeResult::Ok);
    TestTrue(TEXT("Overflow records an incident"), hasLoss);
    TestTrue(TEXT("Failure reports possible loss, not an exact count"),
        overflowLoss.Reason == ELibraPrivateCpuSpriteEventLossReason::OperationFailed && !overflowLoss.bCountExact);
    effect->TickComponent(0.0f, LEVELTICK_All, nullptr); // Deliver any deferred runtime-error hint.
    effect->EventCapacity = 256;
    if (!TestEqual(TEXT("Register for source invalidation"),
            effect->ConfigurePrivateCpuSpriteEventConsumer(actor), ELibraRuntimeResult::Ok) ||
        !TestEqual(TEXT("Restart for source invalidation"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    for (auto frame = 0; frame < 120 && effect->bIsPlaying && !effect->HasPrivateCpuSpriteEventBatch(); ++frame)
    {
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    }
    if (TestTrue(TEXT("A batch is pending before reimport"), effect->HasPrivateCpuSpriteEventBatch()))
    {
        auto bytes = TArray<uint8>{};
        bytes.Append(asset->GetPackageBytes().GetData(), asset->GetPackageBytes().Num());
        TestEqual(TEXT("Reimport changes source revision"), asset->SetPackageBytes(bytes), ELibraRuntimeResult::Ok);
        auto batch = FLibraPrivateCpuSpriteEventBatch{};
        auto available = false;
        TestEqual(TEXT("Stale batch is quarantined, not transferred"),
            effect->TakePrivateCpuSpriteEventBatch(actor, batch, available), ELibraRuntimeResult::NotReady);
        TestFalse(TEXT("No stale transfer"), available);
        TestEqual(TEXT("Source invalidation retires Sprite"), effect->GetNativeDrawPrimitiveCount(), 0);
        TestTrue(TEXT("Quarantined batch remains until explicit abandonment"), effect->HasPrivateCpuSpriteEventBatch());
        auto staleStatus = ELibraCpuSpriteEventDiagnosticStatus::Empty;
        TestEqual(TEXT("Quarantine state remains pollable"),
            effect->GetExperimentalCpuSpriteEventStatus(staleStatus), ELibraRuntimeResult::Ok);
        TestTrue(TEXT("Stale batch is quarantined, not lost yet"),
            staleStatus == ELibraCpuSpriteEventDiagnosticStatus::BatchQuarantined);
    }
    TestEqual(TEXT("Abandonment retires and explicitly loses pending events"),
        effect->AbandonPrivateCpuSpriteEventBatch(), ELibraRuntimeResult::Ok);
    TestFalse(TEXT("Abandoned batch is no longer available"), effect->HasPrivateCpuSpriteEventBatch());
    auto abandoned = FLibraCpuSpriteEventLossDiagnostic{};
    hasLoss = false;
    TestEqual(TEXT("Abandonment loss is reported"),
        effect->TakeExperimentalCpuSpriteEventLoss(abandoned, hasLoss), ELibraRuntimeResult::Ok);
    TestTrue(TEXT("Abandoned event count is exact"),
        hasLoss && abandoned.Reason == ELibraPrivateCpuSpriteEventLossReason::Abandoned &&
        abandoned.bCountExact && abandoned.KnownEventCount > 0);
    if (!TestEqual(TEXT("Register for teardown case"),
            effect->EnableExperimentalCpuSpriteEventBatches(actor), ELibraRuntimeResult::Ok) ||
        !TestEqual(TEXT("Restart for teardown case"), effect->Play(), ELibraRuntimeResult::Ok))
    {
        return false;
    }
    for (auto frame = 0; frame < 120 && effect->bIsPlaying && !effect->HasPrivateCpuSpriteEventBatch(); ++frame)
    {
        effect->TickComponent(1.0f / 60.0f, LEVELTICK_All, nullptr);
    }
    auto* internal = actor->FindComponentByClass<ULibraSpawnableComponent>();
    if (TestNotNull(TEXT("Root owns the internal Host component"), internal) &&
        TestTrue(TEXT("A batch is pending before teardown"), effect->HasPrivateCpuSpriteEventBatch()))
    {
        TestEqual(TEXT("Teardown retires rather than accepts the batch"),
            internal->RetirePrivateCpuSpriteEventBatchForTeardown(), ELibraRuntimeResult::Ok);
        auto teardownLoss = FLibraCpuSpriteEventLossDiagnostic{};
        hasLoss = false;
        TestEqual(TEXT("Teardown loss reaches the Root diagnostic API"),
            effect->TakeExperimentalCpuSpriteEventLoss(teardownLoss, hasLoss), ELibraRuntimeResult::Ok);
        TestTrue(TEXT("Teardown loss has an exact pending count"),
            hasLoss && teardownLoss.Reason == ELibraPrivateCpuSpriteEventLossReason::Teardown &&
            teardownLoss.bCountExact && teardownLoss.KnownEventCount > 0);
    }
    return found;
}

#endif
