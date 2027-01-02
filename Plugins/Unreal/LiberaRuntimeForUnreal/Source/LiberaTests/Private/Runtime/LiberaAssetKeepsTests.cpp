// An effect that comes, goes and comes again: what its plays share and had to build (models, pictures, materials) is still there when none
// of them is left, and goes with the effect's asset. So do the pools that Prewarm prepared.
#include "LiberaNativeRenderRhiTestSupport.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "GameDelegates.h"
#include "LiberaPreparedPoolLibrary.h"
#include "LiberaTestSkip.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Render/LiberaSharedMaterials.h"
#include "EngineUtils.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

namespace LiberaAssetKeepsTests
{
using FMade = TSet<TWeakObjectPtr<UObject>>;

// What the plugin makes once for the whole process, whichever effect needs it first: its quad and its pictures of one pixel.
static bool IsOfThePlugin(const UObject& object)
{
    const auto* picture = Cast<UTexture2D>(&object);
    return object.GetName() == TEXT("LiberaSpriteQuad") || (picture && picture->GetSizeX() == 1 && picture->GetSizeY() == 1);
}

// The models, pictures and materials that were made at run time for an effect. The first play counts too: what it leaves behind is found again
// by the next one, which then makes nothing.
static FMade Made()
{
    auto made = FMade{};
    for (TObjectIterator<UObject> object; object; ++object)
        if (object->GetOutermost() == GetTransientPackage() && (object->IsA<UStaticMesh>() || object->IsA<UTexture>() || object->IsA<UMaterialInstanceDynamic>()) &&
            !IsOfThePlugin(**object))
            made.Add(*object);
    return made;
}
template <typename T>
static int32 Count(const FMade& made)
{
    auto count = 0;
    for (const auto& item : made) count += item.IsValid() && item->IsA<T>();
    return count;
}
static void Collect(UWorld& world)
{
    world.SendAllEndOfFrameUpdates(); // the sprites of effects share a draw, which goes at the end of the frame
    FlushRenderingCommands();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); // what the asset let go in the first one
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaAssetKeepsTest, "Libera.Runtime.AssetKeepsWhatIsShared",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaAssetKeepsTest::RunTest(const FString&)
{
    using namespace LiberaNativeRenderRhiTests;
    using namespace LiberaAssetKeepsTests;
    auto directory = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineTestsFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEngineTestsFixtures"));
    if (GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5)
        return LiberaTestSkip::Skip(*this, TEXT("gpu:sm5"), TEXT("needs a real SM5 RHI"));
    auto* world = CreateWorld(*this, TEXT("LiberaAssetKeepsWorld"));
    if (!world) return false;
    auto shared = 0;
    const auto names = {TEXT("procedural/FixedModel"), TEXT("procedural/EnergyBall"), TEXT("procedural/Petals"), TEXT("procedural/FresnelBall"),
        TEXT("vertex-animation"), TEXT("direct-sprite")};

    // What the assets keep refers to nothing of the world that played them: it is collected while they are loaded.
    if (auto* ended = CreateWorld(*this, TEXT("LiberaAssetKeepsEndedWorld")))
    {
        Collect(*ended);
        const auto before = Made();
        auto assets = TArray<TStrongObjectPtr<ULiberaSpawnableAsset>>{};
        auto gone = TArray<TWeakObjectPtr<UObject>>{ended};
        for (const auto* name : names)
        {
            auto bytes = TArray<uint8>{};
            auto& package = assets.Emplace_GetRef(NewObject<ULiberaSpawnableAsset>());
            if (!TestTrue(FString(TEXT("Read ")) + name, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp")))) ||
                !TestEqual(FString(TEXT("Accept ")) + name, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) continue;
            auto* actor = ended->SpawnActor<AActor>();
            auto* effect = NewObject<ULiberaEffectComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = package.Get();
            actor->SetRootComponent(effect);
            effect->RegisterComponent();
            TestEqual(FString(name) + TEXT(" is prepared"), effect->Prewarm(), ELiberaRuntimeResult::Ok);
            TestEqual(FString(name) + TEXT(" plays in the world that ends"), effect->Play(), ELiberaRuntimeResult::Ok);
            for (auto frame = 0; frame < 3; ++frame) StepFrame(*ended, *effect, 1.0f / 30);
            gone.Add(actor);
            gone.Add(effect);
        }
        DestroyWorld(ended);
        Collect(*world);
        for (const auto& item : gone) TestFalse(TEXT("Nothing of the ended world is left: ") + GetFullNameSafe(item.Get(true)), item.IsValid(true));
        TestTrue(TEXT("The assets still keep what was built in it"), Count<UObject>(Made().Difference(before)) >= 5);
    }
    Collect(*world);
    for (const auto* name : names)
    {
        auto bytes = TArray<uint8>{};
        auto package = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
        if (!TestTrue(FString(TEXT("Read ")) + name, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp")))) ||
            !TestEqual(FString(TEXT("Accept ")) + name, package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) continue;
        // Starts an effect, draws it, and takes it away. What it made, and the milliseconds of its start.
        const auto play = [&](ULiberaSpawnableAsset& asset, double& milliseconds)
        {
            Collect(*world);
            const auto before = Made();
            auto* actor = world->SpawnActor<AActor>();
            auto* effect = NewObject<ULiberaEffectComponent>(actor);
            effect->bAutoPlay = false;
            effect->Package = &asset;
            actor->SetRootComponent(effect);
            effect->RegisterComponent();
            const auto began = FPlatformTime::Seconds();
            TestEqual(FString(name) + TEXT(" plays: ") + effect->LastError, effect->Play(), ELiberaRuntimeResult::Ok);
            milliseconds = (FPlatformTime::Seconds() - began) * 1000;
            for (auto frame = 0; frame < 3; ++frame) StepFrame(*world, *effect, 1.0f / 30);
            auto made = Made().Difference(before);
            actor->Destroy();
            Collect(*world);
            return made;
        };
        auto first = 0.0, second = 0.0;
        {
            // What the plugin makes once for the whole process (its quad, its white pixel) is no effect's: this play makes it.
            auto other = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
            TestEqual(FString(TEXT("Accept it for another asset: ")) + name, other->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok);
            play(*other, first);
        }
        const auto made = play(*package, first);
        const auto meshes = Count<UStaticMesh>(made), materials = Count<UMaterialInstanceDynamic>(made);
        const auto again = play(*package, second);
        shared += meshes + materials;
        AddInfo(FString::Printf(TEXT("%s: %d models and %d materials stay; the first start %.2f ms, the next %.2f ms"), name, meshes, materials, first, second));
        TestEqual(FString(name) + TEXT(": the next play builds no model"), Count<UStaticMesh>(again), 0);
        TestEqual(FString(name) + TEXT(": nothing more stays after it"), Count<UObject>(again), 0);

        // Another package: what was built for the first one goes, though the asset stays.
        TestEqual(FString(name) + TEXT(": the same bytes again"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok);
        Collect(*world);
        TestEqual(FString(name) + TEXT(": nothing stays when the asset gets a package"), Count<UObject>(made), 0);

        const auto last = play(*package, first);
        package.Reset();
        Collect(*world);
        TestEqual(FString(name) + TEXT(": nothing stays without the asset"), Count<UObject>(last), 0);
    }
    TestTrue(TEXT("The effects have something to keep"), shared >= 5);

    // The level that prepared an effect goes, the next one plays from the pool, and the pool goes with the asset.
    const auto pools = [&]
    {
        auto all = FLiberaPreparedPoolStatistics{};
        TestTrue(TEXT("The game tells its pools"), ULiberaPreparedPoolLibrary::GetPreparedPoolStatistics(world, all));
        return all.Pools;
    };
    const auto before = pools();
    auto bytes = TArray<uint8>{};
    auto package = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
    TestTrue(TEXT("Read the sprite"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("direct-sprite.lfxp"))));
    TestEqual(TEXT("Accept the sprite"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok);
    const auto place = [&](UWorld& level)
    {
        auto* actor = level.SpawnActor<AActor>();
        auto* effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package.Get();
        actor->SetRootComponent(effect);
        effect->RegisterComponent();
        effect->PreparedHostCapacity = 1;
        return effect;
    };
    if (auto* level = CreateWorld(*this, TEXT("LiberaAssetKeepsLevel")))
    {
        TestEqual(TEXT("A level prepares the effect"), place(*level)->Prewarm(), ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("One pool more"), pools(), before + 1);
        // Two play in the level and one of them goes: a trim in the other world frees its host, and not the one that plays.
        auto* stays = place(*level);
        auto* goes = place(*level);
        TestEqual(TEXT("The first plays"), stays->Play(), ELiberaRuntimeResult::Ok);
        TestEqual(TEXT("The second plays"), goes->Play(), ELiberaRuntimeResult::Ok);
        StepFrame(*level, *stays, 1.0f / 30);
        goes->GetOwner()->Destroy();
        Collect(*level);
        StepFrame(*level, *stays, 1.0f / 30); // a host is used again when the frame that it was drawn in is over (Player::releaseHost)
        TestTrue(TEXT("The other world trims the pools"), ULiberaPreparedPoolLibrary::TrimPreparedPools(world, 1));
        auto trimmed = FLiberaPreparedPoolStatistics{};
        ULiberaPreparedPoolLibrary::GetPreparedPoolStatistics(world, trimmed);
        TestEqual(TEXT("The statistics of a world count what plays in another"), trimmed.Active, int64(1));
        TestTrue(TEXT("The trim has freed something"), trimmed.Trimmed > 0);
        StepFrame(*level, *stays, 1.0f / 30);
        TestEqual(TEXT("The effect plays on"), stays->LastResult, ELiberaRuntimeResult::Ok);
        TestTrue(TEXT("with its prepared host"), stays->UsesPreparedStorage());
        DestroyWorld(level);
        Collect(*world);
        TestEqual(TEXT("The pool outlives its level"), pools(), before + 1);
    }
    auto* effect = place(*world);
    TestEqual(TEXT("The next level plays the effect"), effect->Play(), ELiberaRuntimeResult::Ok);
    TestTrue(TEXT("from the pool"), effect->UsesPreparedStorage());
    StepFrame(*world, *effect, 1.0f / 30);
    effect->GetOwner()->Destroy();
    Collect(*world);
    FGameDelegates::Get().GetEndPlayMapDelegate().Broadcast();
    TestEqual(TEXT("No pool is left when Play ends in the editor"), pools(), 0);
    TestEqual(TEXT("The next Play prepares again"), place(*world)->Prewarm(), ELiberaRuntimeResult::Ok);
    TestEqual(TEXT("one pool"), pools(), 1);
    for (TActorIterator<AActor> actor(world); actor; ++actor)
        if (actor->FindComponentByClass<ULiberaEffectComponent>()) actor->Destroy();
    package.Reset();
    Collect(*world);
    TestEqual(TEXT("No pool stays without the asset"), pools(), 0);
    DestroyWorld(world);
    return true;
}
#endif
