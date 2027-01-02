// An effect that comes, goes and comes again: what its plays share and had to build (models, pictures, materials) is still there when none
// of them is left, and goes with the effect's asset.
#include "LiberaNativeRenderRhiTestSupport.h"
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "LiberaTestSkip.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Render/LiberaSharedMaterials.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

namespace LiberaAssetKeepsTests
{
using FMade = TSet<TWeakObjectPtr<UObject>>;

// The models, pictures and materials that were made at run time.
static FMade Made()
{
    auto made = FMade{};
    for (TObjectIterator<UObject> object; object; ++object)
        if (object->GetOutermost() == GetTransientPackage() && (object->IsA<UStaticMesh>() || object->IsA<UTexture>() || object->IsA<UMaterialInstanceDynamic>()))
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
    for (const auto* name : {TEXT("procedural/FixedModel"), TEXT("procedural/EnergyBall"), TEXT("procedural/Petals"), TEXT("procedural/FresnelBall"),
             TEXT("vertex-animation"), TEXT("direct-sprite")})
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
    DestroyWorld(world);
    return true;
}
#endif
