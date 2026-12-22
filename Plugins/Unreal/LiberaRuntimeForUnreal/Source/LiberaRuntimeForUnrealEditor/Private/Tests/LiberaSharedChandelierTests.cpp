#if WITH_DEV_AUTOMATION_TESTS
#include "Components/LiberaPointSourceComponent.h"
#include "LiberaTestSkip.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// #201 stage C: Shared Point Sets in a real Unreal world, same expectations as the .NET --shared-chandelier scenario,
// Unity's LiberaSharedChandelierVerification and Godot's shared_chandelier_smoke. Three chandelier actors carry a Libera
// Point Source (A: one child Scene Component a candle, B: Local Points, C: Set World Points) under one shared name; ONE
// effect spawns a flame on every candle. B is destroyed: its candles read Alive 0 (flames of size 0) during the grace,
// then they are gone. Before anything publishes, the effect's read is a dangling read (#203 stage C). #217: the hard
// dependencies of dependency-check.unreal.lfxp's table (ULiberaSpawnableAsset::CheckDependencies).
// Fixtures: `LiberaFx.Tests --shared-chandelier-fixtures <dir>`, passed as -LiberaSharedChandelierFixtures=<dir>.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaSharedChandelierTest, "Libera.Runtime.SharedChandelier",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FChandelierFixture
{
    FString Name;
    FVector Position; // Libera metres, Y up
    TArray<FVector> Candles;
};

// Libera (x right, y up, z forward) metres → Unreal (x forward, y right, z up) centimetres.
FVector ToUnreal(const FVector &libera)
{
    return FVector(libera.Z, libera.X, libera.Y) * 100;
}

struct FFlame
{
    FVector Position; // Libera metres, relative to the effect (at the world origin)
    double Size = 0;
};
} // namespace

bool FLiberaSharedChandelierTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaSharedChandelierFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaSharedChandelierFixtures"));
    }
    TArray<FString> lines;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read shared-chandelier.txt"), FFileHelper::LoadFileToStringArray(lines, *FPaths::Combine(directory, TEXT("shared-chandelier.txt")))) ||
        !TestTrue(TEXT("Read shared-chandelier.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("shared-chandelier.lfxp")))))
        return false;
    FGuid system;
    FString sharedName, removed;
    double rise = 0, life = 0, size = 0, tolerance = 0;
    TArray<FChandelierFixture> chandeliers;
    for (const auto &line : lines)
    {
        TArray<FString> words;
        line.ParseIntoArrayWS(words);
        if (words.Num() == 2 && words[0] == TEXT("system")) FGuid::Parse(words[1], system);
        else if (words.Num() == 2 && words[0] == TEXT("name")) sharedName = words[1];
        else if (words.Num() == 2 && words[0] == TEXT("remove")) removed = words[1];
        else if (words.Num() == 2 && words[0] == TEXT("rise")) rise = FCString::Atod(*words[1]);
        else if (words.Num() == 2 && words[0] == TEXT("life")) life = FCString::Atod(*words[1]);
        else if (words.Num() == 2 && words[0] == TEXT("size")) size = FCString::Atod(*words[1]);
        else if (words.Num() == 2 && words[0] == TEXT("tolerance")) tolerance = FCString::Atod(*words[1]);
        else if (words.Num() == 5 && words[0] == TEXT("chandelier"))
            chandeliers.Add({words[1], FVector(FCString::Atod(*words[2]), FCString::Atod(*words[3]), FCString::Atod(*words[4])), {}});
        else if (words.Num() == 5 && words[0] == TEXT("candle"))
            if (auto *owner = chandeliers.FindByPredicate([&](const auto &item) { return item.Name == words[1]; }))
                owner->Candles.Add(FVector(FCString::Atod(*words[2]), FCString::Atod(*words[3]), FCString::Atod(*words[4])));
    }
    if (!TestTrue(TEXT("shared-chandelier.txt is complete"), system.IsValid() && !sharedName.IsEmpty() && chandeliers.Num() == 3 &&
                                                                  rise > 0 && life > 0 && size > 0 && tolerance > 0))
        return false;

    // #217: dependency-check.unreal.lfxp's table names a resource that exists, one that does not and one only by its
    // display name: the asset reports exactly the last two (and warns about them when it gets the bytes).
    {
        TArray<uint8> checkBytes;
        if (!TestTrue(TEXT("Read dependency-check.unreal.lfxp"),
                      FFileHelper::LoadFileToArray(checkBytes, *FPaths::Combine(directory, TEXT("dependency-check.unreal.lfxp")))))
            return false;
        AddExpectedMessage(TEXT("/Game/LiberaMissing/Gone.Gone"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
        AddExpectedMessage(TEXT("Lantern Glass"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
        auto *checked = NewObject<ULiberaSpawnableAsset>();
        if (!TestEqual(TEXT("Accept the dependency-check package"), checked->SetPackageBytes(checkBytes), ELiberaRuntimeResult::Ok)) return false;
        TArray<FString> problems;
        const auto count = checked->CheckDependencies(problems);
        const auto text = FString::Join(problems, TEXT("\n"));
        TestTrue(FString::Printf(TEXT("The table's missing and display-name-only resources are reported, nothing else (%s)"), *text),
                 count == 2 && problems.Num() == 2 && text.Contains(TEXT("/Game/LiberaMissing/Gone.Gone")) && text.Contains(TEXT("Lantern Glass")) &&
                     !text.Contains(TEXT("/Engine/BasicShapes/Cube.Cube")) && !text.Contains(TEXT("builtin:")) && !text.Contains(TEXT("Candle Flame")));
    }

    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;
    auto init = UWorld::InitializationValues()
                    .AllowAudioPlayback(false)
                    .CreatePhysicsScene(false)
                    .RequiresHitProxies(false)
                    .CreateNavigation(false)
                    .CreateAISystem(false)
                    .ShouldSimulatePhysics(false);
    auto *world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
    if (!TestNotNull(TEXT("Isolated game world"), world)) return false;
    ON_SCOPE_EXIT
    {
        world->DestroyWorld(false);
    };
    // The effect at the world origin, default Unreal basis (centimetres, Z up).
    auto *actor = world->SpawnActor<AActor>();
    auto *root = NewObject<USceneComponent>(actor);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto *effect = NewObject<ULiberaSpawnableComponent>(actor);
    effect->bAutoPlay = false;
    effect->Package = package;
    actor->AddInstanceComponent(effect);
    effect->RegisterComponent();
    const auto prepared = effect->PrewarmEffect();
    const auto played = prepared == ELiberaRuntimeResult::Ok ? effect->Play() : prepared;
    if (played != ELiberaRuntimeResult::Ok)
    {
        AddError(FString::Printf(TEXT("Effect prepare=%d play=%d: %s"), static_cast<int32>(prepared), static_cast<int32>(played), *effect->LastError));
        return false;
    }
    // #374: of Left, NoSuchSocket and Right the second is missing: Right stays point 2, the missing one is warned about once.
    {
        auto *hero = world->SpawnActor<AActor>();
        auto *mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
        for (const auto &[name, x] : {TPair<FName, double>(TEXT("Left"), -30), TPair<FName, double>(TEXT("Right"), 30)})
        {
            auto *socket = NewObject<UStaticMeshSocket>(mesh);
            socket->SocketName = name;
            socket->RelativeLocation = FVector(x, 0, 0);
            mesh->AddSocket(socket);
        }
        auto *body = NewObject<UStaticMeshComponent>(hero);
        body->SetStaticMesh(mesh);
        hero->SetRootComponent(body);
        body->RegisterComponent();
        auto *hands = NewObject<ULiberaPointSourceComponent>(hero);
        hands->SharedName = TEXT("Hero/Hands");
        hands->Sockets = {TEXT("Left"), TEXT("NoSuchSocket"), TEXT("Right")};
        hands->SetupAttachment(body);
        hands->RegisterComponent();
        AddExpectedMessage(TEXT("NoSuchSocket"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
        TestTrue(TEXT("A source with a missing socket publishes"), hands->Publish() && hands->Publish());
        const auto places = hands->GetPublishedPoints();
        TestTrue(TEXT("The socket after the missing one keeps its number"),
                 places.Num() == 3 && places[0].Equals(FVector(-30, 0, 0)) && places[2].Equals(FVector(30, 0, 0)));
        FLiberaSharedPointStats handStats;
        TestTrue(TEXT("Only the sockets that are there count as points"),
                 ULiberaPointSourceComponent::GetSharedPointStats(world, TEXT("Hero/Hands"), handStats) && handStats.Publishers == 1 && handStats.Points == 2);
        hands->SetPointAttribute(TEXT("Alive"), {FVector4(1, 0, 0, 0)});
        TestFalse(TEXT("Alive stays reserved"), hands->Publish());
        hero->Destroy();
    }
    TArray<ULiberaPointSourceComponent *> sources;
    TMap<FString, AActor *> actors;
    const auto tick = [&] {
        for (auto *source : sources)
            if (IsValid(source)) source->TickComponent(1.0f / 60, LEVELTICK_All, &source->PrimaryComponentTick);
        effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    };
    // Nothing publishes yet: the effect's read dangles.
    tick();
    tick();
    const auto dangling = ULiberaPointSourceComponent::GetUnpublishedSharedPointNames(world);
    TestTrue(TEXT("An unpublished shared name the effect reads dangles"), dangling.Num() == 1 && dangling[0] == sharedName);

    for (const auto &fixture : chandeliers)
    {
        auto *chandelier = world->SpawnActor<AActor>();
        auto *base = NewObject<USceneComponent>(chandelier);
        chandelier->SetRootComponent(base);
        base->RegisterComponent();
        chandelier->SetActorLocation(ToUnreal(fixture.Position));
        auto *source = NewObject<ULiberaPointSourceComponent>(chandelier);
        source->SharedName = sharedName;
        source->SetupAttachment(base);
        chandelier->AddInstanceComponent(source);
        source->RegisterComponent();
        if (fixture.Name == TEXT("A"))
        {
            // One child component a candle.
            source->bIncludeChildComponents = true;
            for (const auto &candle : fixture.Candles)
            {
                auto *child = NewObject<USceneComponent>(chandelier);
                child->SetupAttachment(source);
                child->RegisterComponent();
                child->SetWorldLocation(ToUnreal(candle));
            }
        }
        else if (fixture.Name == TEXT("B"))
            for (const auto &candle : fixture.Candles) source->LocalPoints.Add(ToUnreal(candle - fixture.Position));
        else
        {
            TArray<FVector> points;
            for (const auto &candle : fixture.Candles) points.Add(ToUnreal(candle));
            source->SetWorldPoints(points);
        }
        sources.Add(source);
        actors.Add(fixture.Name, chandelier);
    }
    const auto flames = [&] {
        TArray<FFlame> out;
        uint32 count = 0;
        if (effect->ReadCpuParticleCount(system, count) != ELiberaRuntimeResult::Ok) return out;
        for (uint32 index = 0; index < count; ++index)
        {
            uint64 id = 0;
            double x, y, z, r, g, b, a, sx, sy;
            if (effect->ReadCpuParticleAt(system, index, id, x, y, z, r, g, b, a, sx, sy) == ELiberaRuntimeResult::Ok)
                out.Add({FVector(x, y, z), sx});
        }
        return out;
    };
    const auto onCandle = [&](const FFlame &flame, const FVector &candle) {
        return FMath::Abs(flame.Position.X - candle.X) < tolerance && FMath::Abs(flame.Position.Z - candle.Z) < tolerance &&
               flame.Position.Y > candle.Y - tolerance && flame.Position.Y < candle.Y + rise * life + .05;
    };
    for (auto frame = 0; frame < 60; ++frame) tick();
    TestEqual(TEXT("Advance succeeded"), effect->LastResult, ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("A published name no longer dangles"), ULiberaPointSourceComponent::GetUnpublishedSharedPointNames(world).IsEmpty());
    auto current = flames();
    TArray<FVector> candles;
    for (const auto &fixture : chandeliers) candles.Append(fixture.Candles);
    AddInfo(FString::Printf(TEXT("%d flames over %d candles"), current.Num(), candles.Num()));
    if (!TestTrue(TEXT("The effect spawns flames"), current.Num() > 0)) return false;
    for (const auto &flame : current)
        if (!candles.ContainsByPredicate([&](const FVector &candle) { return onCandle(flame, candle); }))
        {
            AddError(FString::Printf(TEXT("Flame at %s sits on no candle"), *flame.Position.ToString()));
            return false;
        }
    for (const auto &candle : candles)
        TestTrue(FString::Printf(TEXT("Candle %s has a flame"), *candle.ToString()),
                 current.ContainsByPredicate([&](const FFlame &flame) { return onCandle(flame, candle); }));
    TestTrue(TEXT("Published candles burn at full size"),
             !current.ContainsByPredicate([&](const FFlame &flame) { return FMath::Abs(flame.Size - size) > 1e-5; }));
    FLiberaSharedPointStats stats;
    TestTrue(TEXT("Shared point stats"), ULiberaPointSourceComponent::GetSharedPointStats(world, sharedName, stats));
    TestTrue(TEXT("Three publishers, six candles, one reader"), stats.Publishers == 3 && stats.Points == candles.Num() && stats.Readers == 1);

    // B is destroyed: its Point Source leaves the name.
    const auto *gone = chandeliers.FindByPredicate([&](const auto &item) { return item.Name == removed; });
    if (!TestNotNull(TEXT("The removed chandelier is listed"), gone)) return false;
    sources.Remove(Cast<ULiberaPointSourceComponent>(actors[removed]->GetComponentByClass(ULiberaPointSourceComponent::StaticClass())));
    actors[removed]->Destroy();
    for (auto frame = 0; frame < 40; ++frame) tick();
    current = flames();
    auto onRemoved = 0;
    for (const auto &flame : current)
    {
        const auto removedCandle = gone->Candles.ContainsByPredicate([&](const FVector &candle) { return onCandle(flame, candle); });
        if (removedCandle) ++onRemoved;
        if (removedCandle ? flame.Size > 1e-6 : FMath::Abs(flame.Size - size) > 1e-5)
        {
            AddError(FString::Printf(TEXT("Flame at %s has size %f after the removal"), *flame.Position.ToString(), flame.Size));
            return false;
        }
    }
    TestTrue(TEXT("The removed candles read Alive 0 (size 0) during the grace"), onRemoved > 0);
    for (auto frame = 0; frame < 150; ++frame) tick();
    current = flames();
    TestFalse(TEXT("After the grace the removed candles are gone"), current.ContainsByPredicate([&](const FFlame &flame) {
        return gone->Candles.ContainsByPredicate([&](const FVector &candle) { return onCandle(flame, candle); });
    }));
    TestTrue(TEXT("Shared point stats after the removal"), ULiberaPointSourceComponent::GetSharedPointStats(world, sharedName, stats));
    TestTrue(TEXT("Two publishers remain"), stats.Publishers == 2);
    return true;
}
#endif
