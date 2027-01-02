#include "LiberaGameApiScene.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "UObject/WeakObjectPtr.h"

// docs/design/unreal-one-component.md, risk 1: an effect that is over is collected, with everything that its play has made: components, package,
// materials, meshes and textures. What a scene primitive or a light still holds would stay, so this also says that they are gone. Each row plays
// twice: what the plugin and the engine keep for the next play (shipped materials, pools) is made in the first and is no finding.
// The models and pictures that the plays of an effect share belong to its asset, which holds them until it is collected itself: they go in
// the collection after that one. Everything else goes in the first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaCollectedEffectTest, "Libera.Runtime.EffectIsCollected",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaCollectedEffectTest
{
using namespace LiberaGameApiTest;

enum class EEnd : uint8 { StoppedThenDestroyed, ActorDestroyed, ComponentDestroyed, LetGo, LevelClosed, WorldGoesWithoutEndPlay, Held };
static const TCHAR* const kLbEnds[] = {TEXT("stopped, then destroyed"), TEXT("the actor is destroyed while it plays"),
    TEXT("the component is destroyed while it plays"), TEXT("nobody holds the component any more"), TEXT("the level is closed"), TEXT("the world goes and nobody hears EndPlay"), TEXT("held")};

static TSet<FObjectKey> Objects()
{
    auto all = TSet<FObjectKey>{};
    for (TObjectIterator<UObject> it; it; ++it) all.Add(FObjectKey(*it));
    return all;
}

// A model or a picture, or a part of one.
static bool IsShared(const UObject& object)
{
    for (const auto* part = &object; part; part = part->GetOuter())
        if (part->IsA<UStaticMesh>() || part->IsA<UTexture>()) return true;
    return false;
}

// Plays the package once in a world of its own. The objects that it made and that are still there after they had to go, by class and name.
static TArray<FString> Left(FAutomationTestBase& test, const FString& file, EEnd end)
{
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    auto held = TStrongObjectPtr<UObject>{};
    auto made = TArray<TPair<FWeakObjectPtr, FString>>{};
    {
        auto* instance = NewObject<UGameInstance>(GEngine);
        instance->AddToRoot();
        instance->Init();
        const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
        auto scene = FGameScene{test};
        scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        scene.World->SetGameInstance(instance);
        // What the engine makes for each world is not looked for, as the engine keeps some of it (a pool of Niagara's). The world itself is.
        const auto before = Objects();
        made.Emplace(FWeakObjectPtr(scene.World), scene.World->GetFullName());
        if (auto* asset = scene.Read(file))
        {
            scene.Place(asset);
            if (end == EEnd::LevelClosed) scene.Actor->DispatchBeginPlay(); // so that it hears EndPlay
            if (scene.Play()) scene.Step(5);
            const auto name = FPaths::GetBaseFilename(file);
            const auto gpu = name.EndsWith(TEXT("-gpu")) || name.StartsWith(TEXT("values-gpu-")) || name.StartsWith(TEXT("generated-"));
            test.TestTrue(FString::Printf(TEXT("%s plays and draws"), *FPaths::GetBaseFilename(file)),
                (gpu ? scene.Effect->GetGpuInstanceCount() : scene.Effect->GetRenderObjectCount()) > 0);
            for (TObjectIterator<UObject> it; it; ++it)
                if (!before.Contains(FObjectKey(*it))) made.Emplace(FWeakObjectPtr(*it), it->GetFullName());
            test.TestTrue(TEXT("The component and its package are among what is looked for"),
                made.ContainsByPredicate([&](const auto& item) { return item.Key == scene.Effect; }) &&
                made.ContainsByPredicate([&](const auto& item) { return item.Key == asset; }));
            // The textures that a GPU system makes for itself: the picture of a fluid, the values of a ribbon's particles.
            const auto* texture = name.StartsWith(TEXT("generated-")) ? TEXT("LiberaFluidOutputTexture ") : name.StartsWith(TEXT("values-gpu-")) ? TEXT("TextureRenderTarget2D ") : nullptr;
            if (texture) test.TestTrue(FString::Printf(TEXT("%s makes a %s"), *name, texture),
                made.ContainsByPredicate([&](const auto& item) { return item.Value.StartsWith(texture); }));
            if (end == EEnd::Held) held.Reset(scene.Effect);
            if (end == EEnd::StoppedThenDestroyed)
            {
                scene.Effect->Stop();
                scene.Step(2);
            }
            if (end == EEnd::ComponentDestroyed) scene.Effect->DestroyComponent();
            else if (end == EEnd::LetGo)
            {
                // Nothing tells the play that it is over but the garbage collector: what the play holds may not hold the component.
                scene.Effect->UnregisterComponent();
                if (scene.Actor->GetRootComponent() == scene.Effect) scene.Actor->SetRootComponent(nullptr);
                scene.Actor->RemoveInstanceComponent(scene.Effect);
                scene.Actor->RemoveOwnedComponent(scene.Effect);
                CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
            }
            else if (end != EEnd::LevelClosed && end != EEnd::WorldGoesWithoutEndPlay) scene.Actor->Destroy();
            FWorldDelegates::OnWorldPostActorTick.Broadcast(scene.World, LEVELTICK_All, static_cast<float>(kLbStep));
            FlushRenderingCommands();
            if (end != EEnd::LevelClosed && end != EEnd::WorldGoesWithoutEndPlay)
            {
                // The world goes on without the effect: it is collected now, not when the level is closed.
                CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
                const auto gone = !made.ContainsByPredicate([&](const auto& item)
                    { const auto* object = item.Key.Get(true); return object && object->GetClass()->GetName().StartsWith(TEXT("Libera")) && object->GetWorld() == scene.World &&
                        object->IsA<UActorComponent>(); });
                if (end != EEnd::Held) test.TestTrue(FString::Printf(TEXT("%s, %s: no component of it is left while the level goes on"),
                    *FPaths::GetBaseFilename(file), kLbEnds[static_cast<int32>(end)]), gone);
            }
        }
        LiberaTestWorld::Destroy(scene.World);
        instance->Shutdown();
        instance->RemoveFromRoot();
    }
    FlushRenderingCommands();
    auto left = TArray<FString>{};
    for (const auto mayShare : {true, false})
    {
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        for (const auto& [object, name] : made)
            if (const auto* there = object.Get(true); there && !(mayShare && IsShared(*there))) left.Add(name + (mayShare ? TEXT(" (after the first collection)") : TEXT(" (after the second collection)")));
    }
    return left;
}
}

bool FLiberaCollectedEffectTest::RunTest(const FString&)
{
    using namespace LiberaCollectedEffectTest;
    FString nodes, samples, fluids, materials;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEffectNodeFixtures="), nodes)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEffectNodeFixtures"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaReferenceFixtures="), samples)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaReferenceFixtures"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaFluidFixtures="), fluids)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaFluidFixtures"));
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaMaterialParameterFixtures="), materials)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaMaterialParameterFixtures"));
    // Sprites and a model on the CPU and on the GPU; a sprite, a ribbon and a light; the picture of a fluid on a ribbon; a GPU ribbon whose
    // material reads the values of its particles from a texture.
    for (const auto& file : {FPaths::Combine(nodes, TEXT("many-renderers.lfxp")), FPaths::Combine(nodes, TEXT("many-renderers-gpu.lfxp")),
             FPaths::Combine(samples, TEXT("CpuTrailLights.lfxp")), FPaths::Combine(fluids, TEXT("generated-ribbon.lfxp")),
             FPaths::Combine(materials, TEXT("values-gpu-trail.lfxp"))})
        for (const auto end : {EEnd::StoppedThenDestroyed, EEnd::ActorDestroyed, EEnd::ComponentDestroyed, EEnd::LetGo, EEnd::LevelClosed, EEnd::WorldGoesWithoutEndPlay})
        {
            Left(*this, file, end);
            const auto left = Left(*this, file, end);
            TestTrue(FString::Printf(TEXT("%s, %s: all is collected, but %d are left: %s"), *FPaths::GetBaseFilename(file), kLbEnds[static_cast<int32>(end)],
                left.Num(), *FString::JoinBy(TArrayView<const FString>(left).Left(12), TEXT(", "), [](const FString& name) { return name; })), left.IsEmpty());
        }
    // What is held is found, so an empty list above means something.
    const auto held = Left(*this, FPaths::Combine(nodes, TEXT("many-renderers.lfxp")), EEnd::Held);
    TestTrue(TEXT("A component that somebody holds is found"), held.ContainsByPredicate([](const FString& name) { return name.StartsWith(TEXT("LiberaEffectComponent ")); }));
    return !HasAnyErrors();
}

// The component alone hears that it is unregistered (docs/design/unreal-one-component.md, step 4): the editor registers it again at every change in
// the Details, and the effect goes on; a world that goes takes the effect's graphics memory with it at once (#274).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaRegisteredAgainTest, "Libera.Runtime.RegisteredAgain",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaRegisteredAgainTest::RunTest(const FString&)
{
    using namespace LiberaGameApiTest;
    auto nodes = FString{};
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEffectNodeFixtures="), nodes)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEffectNodeFixtures"));
    const auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
    for (const auto* name : {TEXT("many-renderers.lfxp"), TEXT("many-renderers-gpu.lfxp")})
    {
        auto scene = FGameScene{*this};
        scene.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        ON_SCOPE_EXIT { LiberaTestWorld::Destroy(scene.World); };
        auto* asset = scene.Read(FPaths::Combine(nodes, name));
        if (!asset) return false;
        scene.Place(asset);
        if (!scene.Play()) return false;
        scene.Step(5);
        auto& effect = *scene.Effect;
        const auto draws = [&] { return effect.GetGpuInstanceCount() + effect.GetRenderObjectCount(); };
        const auto time = effect.GetEffectTime();
        const auto drawn = draws();
        TestTrue(FString::Printf(TEXT("%s draws"), name), drawn > 0);
        effect.ReregisterComponent();
        TestEqual(TEXT("Registered again, it still has what it draws"), draws(), drawn);
        scene.Step();
        TestTrue(TEXT("and it goes on, not from its beginning"), effect.IsPlaying() && effect.GetEffectTime() > time);
        scene.World->bIsTearingDown = true;
        effect.UnregisterComponent();
        TestEqual(TEXT("In a world that goes nothing of it is left at once"), draws(), 0);
        TestFalse(TEXT("nor does it play"), effect.IsPlaying());
        scene.World->bIsTearingDown = false;
    }
    return !HasAnyErrors();
}
#endif
