#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/Level.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderingThread.h"
#include "UObject/StrongObjectPtr.h"

// #394: how many frames an effect lies behind its owner, in real frames of a game world: the engine orders the ticks, not the
// test. The owner is moved in every tick group, by physics, by an animated bone or with its parent. Every case has the number
// of frames that is allowed; less is fine, more is a fault.
// Libera.Runtime.OwnerFollow has the poses between fixed steps, with ticks given by hand.
// Fixture: Places.lfxp (its Output Property "owner" is the Owner Matrix that the effect got), beside RootGameIo.lfxp.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaOwnerFrameTest, "Libera.Runtime.OwnerFrames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaOwnerFrames
{
constexpr auto kLbStep = 1.0f / 60;
constexpr auto kLbMove = 10.0; // cm a frame
constexpr auto kLbOk = ELiberaRuntimeResult::Ok;

enum class EMover : uint8
{
    Tick,       // a tick function in Group moves the owner
    LateOwner,  // the owner's actor ticks in Group and moves itself: the effect ticks after its actor
    Parent,     // the owner is attached to what the tick function moves
    Physics,    // a simulated body
    Bone,       // the owner is attached to a bone of an animated mesh
};

struct FCase
{
    const TCHAR *Name;
    EMover Mover;
    ETickingGroup Group;
    bool bAfterEffect; // in the same group, but after the effect
    int32 Allowed;     // frames behind
};

constexpr FCase kLbCases[] = {
    {TEXT("moved before physics"), EMover::Tick, TG_PrePhysics, false, 0},
    {TEXT("moved when physics starts"), EMover::Tick, TG_StartPhysics, false, 0},
    {TEXT("moved during physics, before the effect"), EMover::Tick, TG_DuringPhysics, false, 0},
    {TEXT("moved during physics, after the effect"), EMover::Tick, TG_DuringPhysics, true, 1},
    {TEXT("moved after physics"), EMover::Tick, TG_PostPhysics, true, 1},
    {TEXT("moved after the update work"), EMover::Tick, TG_PostUpdateWork, true, 1},
    {TEXT("an actor that ticks after physics"), EMover::LateOwner, TG_PostPhysics, false, 0},
    {TEXT("an actor that ticks after the update work"), EMover::LateOwner, TG_PostUpdateWork, false, 0},
    {TEXT("moved with its parent"), EMover::Parent, TG_PrePhysics, false, 0},
    {TEXT("moved by physics"), EMover::Physics, TG_PrePhysics, false, 1},
    {TEXT("on an animated bone"), EMover::Bone, TG_PrePhysics, false, 0},
};

struct FMoveTick : FTickFunction
{
    TWeakObjectPtr<USceneComponent> Target;
    virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef &) override
    {
        if (auto *target = Target.Get()) target->AddWorldOffset(FVector(kLbMove, 0, 0));
    }
    virtual FString DiagnosticMessage() override { return TEXT("LiberaOwnerFrames::FMoveTick"); }
};

struct FStage
{
    UWorld *World = nullptr;
    FMoveTick Mover;

    FStage()
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(true).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->InitializeActorsForPlay(FURL());
        World->GetWorldSettings()->NotifyBeginPlay();
    }
    ~FStage()
    {
        if (Mover.IsTickFunctionRegistered()) Mover.UnRegisterTickFunction();
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        FlushRenderingCommands();
    }
    void Frame()
    {
        ++GFrameCounter; // a tick function runs once per engine frame
        World->Tick(LEVELTICK_All, kLbStep);
        World->SendAllEndOfFrameUpdates();
    }
};

USceneComponent *AddRoot(AActor &actor, USceneComponent *root)
{
    root->SetMobility(EComponentMobility::Movable);
    actor.SetRootComponent(root);
    root->RegisterComponent();
    return root;
}

// The number of frames that the effect lies behind, the largest of all frames; INDEX_NONE: it was in no place of its owner.
int32 Behind(FAutomationTestBase &test, const FCase &row, ULiberaSpawnableAsset &package, bool shared, USkeletalMesh *character, UAnimSequence *walk)
{
    const auto name = FString::Printf(TEXT("%s, %s"), row.Name, shared ? TEXT("together") : TEXT("alone"));
    FStage stage;
    auto *actor = stage.World->SpawnActor<AActor>();
    USceneComponent *place = nullptr;
    auto *moved = actor;
    if (row.Mover == EMover::Physics)
    {
        auto *body = NewObject<USphereComponent>(actor);
        body->SetSphereRadius(10);
        body->SetCollisionProfileName(TEXT("PhysicsActor"));
        place = AddRoot(*actor, body);
        body->SetEnableGravity(false);
        body->SetSimulatePhysics(true);
        body->SetPhysicsLinearVelocity(FVector(kLbMove / kLbStep, 0, 0));
    }
    else
        place = AddRoot(*actor, NewObject<USceneComponent>(actor));
    USkeletalMeshComponent *mesh = nullptr;
    if (row.Mover == EMover::Bone)
    {
        mesh = NewObject<USkeletalMeshComponent>(actor);
        mesh->SetSkeletalMesh(character);
        mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        mesh->SetupAttachment(place);
        mesh->RegisterComponent();
        mesh->PlayAnimation(walk, true);
    }
    if (row.Mover == EMover::Parent)
    {
        auto *child = stage.World->SpawnActor<AActor>();
        AddRoot(*child, NewObject<USceneComponent>(child));
        child->AttachToActor(actor, FAttachmentTransformRules::KeepRelativeTransform);
        moved = child;
    }
    auto *effect = NewObject<ULiberaEffectComponent>(moved);
    effect->SetAutoActivate(false);
    effect->bUseSharedSimulation = shared;
    effect->Package = &package;
    if (mesh) effect->SetupAttachment(mesh, TEXT("hand_l"));
    else effect->SetupAttachment(moved->GetRootComponent());
    effect->RegisterComponent();
    if (row.Mover == EMover::Tick || row.Mover == EMover::Parent || row.Mover == EMover::LateOwner)
    {
        stage.Mover.Target = place;
        stage.Mover.TickGroup = row.Group;
        stage.Mover.EndTickGroup = row.Group;
        stage.Mover.bCanEverTick = true;
        stage.Mover.bStartWithTickEnabled = true;
        stage.Mover.RegisterTickFunction(stage.World->PersistentLevel);
        // As an actor's own tick: the engine lets the components of an actor wait for it.
        if (row.Mover == EMover::LateOwner || !row.bAfterEffect)
            effect->PrimaryComponentTick.AddPrerequisite(stage.World->PersistentLevel, stage.Mover);
        else
            stage.Mover.AddPrerequisite(effect, effect->PrimaryComponentTick);
    }
    if (!test.TestEqual(name + TEXT(": play"), effect->Restart(), kLbOk)) return INDEX_NONE;

    TArray<FVector> places;
    auto behind = 0;
    for (auto frame = 0; frame < 24; ++frame)
    {
        stage.Frame();
        places.Add(effect->GetComponentLocation());
        if (frame < 6) continue; // the first frames of the physics scene and of the animation
        TArray<double> values, world;
        if (effect->GetPropertyValues(TEXT("owner"), values) != kLbOk ||
            effect->ConvertEffectToWorld(ELiberaSpatialValueKind::Transform, values, world) != kLbOk || world.Num() != 16)
        {
            test.AddError(name + TEXT(": the effect has no Owner Matrix"));
            return INDEX_NONE;
        }
        const auto seen = FVector(world[3], world[7], world[11]);
        if (!(FVector::Distance(places[frame], places[frame - 1]) > 0.05))
        {
            test.AddError(name + TEXT(": the owner does not move"));
            return INDEX_NONE;
        }
        auto late = 0;
        while (late <= 4 && FVector::Distance(places[frame - late], seen) > 0.01) ++late;
        if (late > 4)
        {
            test.AddError(FString::Printf(TEXT("%s: the effect saw %s, which is no place of the last frames (now %s)"), *name, *seen.ToString(), *places[frame].ToString()));
            return INDEX_NONE;
        }
        behind = FMath::Max(behind, late);
    }
    return behind;
}
} // namespace LiberaOwnerFrames

bool FLiberaOwnerFrameTest::RunTest(const FString &)
{
    using namespace LiberaOwnerFrames;
    FString file;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaRootGameIoFixture="), file)) return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaRootGameIoFixture"));
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read Places.lfxp"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(FPaths::GetPath(file), TEXT("Places.lfxp"))))) return false;
    const auto package = TStrongObjectPtr<ULiberaSpawnableAsset>(NewObject<ULiberaSpawnableAsset>());
    if (!TestEqual(TEXT("Accept the package"), package->SetPackageBytes(bytes), kLbOk)) return false;
    const auto folder = FString(TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/"));
    const auto character = TStrongObjectPtr<USkeletalMesh>(LoadObject<USkeletalMesh>(nullptr, *(folder + TEXT("TutorialTPP.TutorialTPP"))));
    const auto walk = TStrongObjectPtr<UAnimSequence>(LoadObject<UAnimSequence>(nullptr, *(folder + TEXT("Tutorial_Walk_Fwd.Tutorial_Walk_Fwd"))));
    if (!TestNotNull(TEXT("Character"), character.Get()) || !TestNotNull(TEXT("Walk"), walk.Get())) return false;
    for (const auto shared : {true, false})
        for (const auto &row : kLbCases)
        {
            const auto behind = Behind(*this, row, *package, shared, character.Get(), walk.Get());
            if (behind == INDEX_NONE) continue;
            AddInfo(FString::Printf(TEXT("%s, %s: %d frames behind (allowed %d)"), row.Name, shared ? TEXT("together") : TEXT("alone"), behind, row.Allowed));
            TestTrue(FString::Printf(TEXT("%s, %s: not more than %d frames behind"), row.Name, shared ? TEXT("together") : TEXT("alone"), row.Allowed), behind <= row.Allowed);
        }
    return !HasAnyErrors();
}
#endif
