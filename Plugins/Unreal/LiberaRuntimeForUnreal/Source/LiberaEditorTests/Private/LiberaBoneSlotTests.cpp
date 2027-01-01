#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "LiberaTestSkip.h"
#include "LiberaTestWorld.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "LiberaEffectPlay.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"

// #165 bones and sockets as points (docs/design/bones.md) in Unreal, as Unity's LiberaBoneSlotVerification and Godot's
// bone_slot_smoke: the BulletHell sample, whose particle n follows point n of the slot "Bullets", on two characters
// (SkeletalCube with four sockets). One has the hands, the other a foot, a name that is missing, and the other foot; only
// the list differs. Then the bone moves, and the list changes while it plays. Fixture: `CommentImageSmokeTests
// --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaBoneSlotTest, "Libera.Runtime.BoneSlot",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FBoneSlotCharacter
{
    AActor *Actor = nullptr;
    UPoseableMeshComponent *Mesh = nullptr;
    ULiberaEffectComponent *Effect = nullptr;
};

FBoneSlotCharacter MakeBoneSlotCharacter(UWorld &world, USkeletalMesh &skeletal, ULiberaSpawnableAsset &package, const FTransform &place,
                                         const FString &bones)
{
    auto out = FBoneSlotCharacter{};
    out.Actor = world.SpawnActor<AActor>();
    out.Mesh = NewObject<UPoseableMeshComponent>(out.Actor);
    out.Mesh->SetSkinnedAssetAndUpdate(&skeletal);
    out.Actor->SetRootComponent(out.Mesh);
    out.Mesh->RegisterComponent();
    out.Actor->SetActorTransform(place);
    auto *camera = NewObject<UCameraComponent>(out.Actor);
    camera->RegisterComponent();
    out.Effect = NewObject<ULiberaEffectComponent>(out.Actor);
    out.Effect->SetAutoActivate(false);
    out.Effect->Package = &package;
    out.Effect->EffectAxes = FIntVector(2, 3, 1);
    out.Effect->HostUnitsPerMetre = 100;
    out.Effect->EffectCameraOverride = camera;
    out.Effect->SetupAttachment(out.Mesh);
    // Not at the origin of the mesh: the points are in the space of the effect, not of the mesh.
    out.Effect->SetRelativeLocation(FVector(10, 20, 30));
    out.Effect->RegisterComponent();
    if (!bones.IsEmpty()) out.Effect->SetBoneSlot(TEXT("Bullets"), bones);
    return out;
}
}

bool FLiberaBoneSlotTest::RunTest(const FString &)
{
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
    {
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    }
    FString systemText;
    FGuid system;
    TArray<uint8> bytes;
    if (!TestTrue(TEXT("Read system id"), FFileHelper::LoadFileToString(systemText, *FPaths::Combine(directory, TEXT("bone-slot.system.txt")))) ||
        !TestTrue(TEXT("Parse system id"), FGuid::Parse(systemText.TrimStartAndEnd(), system)) ||
        !TestTrue(TEXT("Read package"), FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, TEXT("bone-slot.lfxp")))))
        return false;
    auto *skeletal = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    if (!TestNotNull(TEXT("SkeletalCube"), skeletal)) return false;
    const auto root = skeletal->GetRefSkeleton().GetBoneName(0);
    // Four sockets for the time of the test.
    auto &sockets = skeletal->GetMeshOnlySocketList();
    const auto before = sockets.Num();
    const TPair<const TCHAR *, FVector> places[] = {{TEXT("Hand_L"), FVector(5, -50, 100)}, {TEXT("Hand_R"), FVector(5, 50, 100)},
                                                    {TEXT("Foot_L"), FVector(0, -20, 1)}, {TEXT("Foot_R"), FVector(0, 20, 1)}};
    for (const auto &[name, at] : places)
    {
        auto *socket = NewObject<USkeletalMeshSocket>(skeletal, NAME_None, RF_Transient);
        socket->SocketName = name;
        socket->BoneName = root;
        socket->RelativeLocation = at;
        // One of them is turned on its bone.
        if (FCString::Strcmp(name, TEXT("Hand_L")) == 0) socket->RelativeRotation = FRotator(10, 20, 30);
        sockets.Add(socket);
    }
    ON_SCOPE_EXIT
    {
        sockets.SetNum(before);
    };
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
        LiberaTestWorld::Destroy(world);
    };
    auto *package = NewObject<ULiberaSpawnableAsset>();
    if (!TestEqual(TEXT("Accept package"), package->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok)) return false;

    // Once, although the slot looks for the missing name again.
    AddExpectedError(TEXT("'Tail' was not found"), EAutomationExpectedErrorFlags::Contains, 1);
    auto one = MakeBoneSlotCharacter(*world, *skeletal, *package, FTransform(FRotator(0, 90, 0), FVector(100, 200, 0)), TEXT("hand_l, Hand_R"));
    auto two = MakeBoneSlotCharacter(*world, *skeletal, *package, FTransform(FRotator(0, -30, 0), FVector(-400, 0, 50)), TEXT("Foot_L, Tail, Foot_R"));
    // A slot name the effect does not have is said once, with the names it has.
    AddExpectedError(TEXT("no External Points slot 'Bulets'. It has: Bullets"), EAutomationExpectedErrorFlags::Contains, 1);
    one.Effect->SetBoneSlot(TEXT("Bulets"), TEXT("hand_l"));
    for (auto *effect : {one.Effect, two.Effect})
        if (!TestEqual(TEXT("Play"), effect->Restart(), ELiberaRuntimeResult::Ok)) return false;

    const auto step = [&](int32 count)
    {
        for (auto index = 0; index < count; ++index)
        {
            for (auto *effect : {one.Effect, two.Effect}) effect->TickComponent(1.0f / 60, LEVELTICK_All, &effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        }
    };
    // Particle point + 1 is at the socket, in the space of the effect: metres, (Y, Z, X) of Unreal. Hidden: past the points.
    const auto follows = [&](const FBoneSlotCharacter &character, int32 point, const TCHAR *socket, const TCHAR *what,
                             const FVector &added = FVector::ZeroVector)
    {
        auto *playback = character.Actor->FindComponentByClass<ULiberaEffectComponent>();
        liberafx::CpuParticleSnapshot snapshots[16];
        SIZE_T count = 0;
        if (!TestNotNull(TEXT("Playback"), playback) ||
            !TestEqual(TEXT("Read CPU particles"), playback->GetPlay()->ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count),
                       ELiberaRuntimeResult::Ok))
            return;
        for (SIZE_T index = 0; index < count; ++index)
        {
            const auto &particle = snapshots[index];
            if (particle.id != static_cast<uint64>(point) + 1) continue;
            if (!socket)
            {
                TestTrue(FString::Printf(TEXT("%s: no particle for point %d"), what, point), particle.size[0] == 0);
                return;
            }
            const auto local = character.Effect->GetComponentTransform().InverseTransformPosition(character.Mesh->GetSocketLocation(socket)) / 100 + added;
            const auto got = FVector(particle.position[2], particle.position[0], particle.position[1]);
            TestTrue(FString::Printf(TEXT("%s: point %d is at %s: %s, not %s"), what, point, socket, *local.ToString(), *got.ToString()),
                     particle.size[0] > 0 && got.Equals(local, 0.001));
            return;
        }
        AddError(FString::Printf(TEXT("%s: no particle %d"), what, point + 1));
    };
    step(1);
    follows(one, 0, TEXT("Hand_L"), TEXT("Hands"));
    follows(one, 1, TEXT("Hand_R"), TEXT("Hands"));
    follows(one, 2, nullptr, TEXT("Hands"));
    follows(two, 0, TEXT("Foot_L"), TEXT("Feet"));
    follows(two, 2, TEXT("Foot_R"), TEXT("Feet"));
    follows(two, 3, nullptr, TEXT("Feet"));

    // The pose of this frame. In a game the effect's tick waits for the mesh, so this holds there too.
    one.Mesh->SetBoneLocationByName(root, one.Mesh->GetBoneLocationByName(root, EBoneSpaces::ComponentSpace) + FVector(30, 0, 200), EBoneSpaces::ComponentSpace);
    one.Mesh->RefreshBoneTransforms();
    step(1);
    follows(one, 0, TEXT("Hand_L"), TEXT("Raised"));
    follows(one, 1, TEXT("Hand_R"), TEXT("Raised"));
    const auto waits = [](UActorComponent &effect, UActorComponent &mesh)
    {
        return effect.PrimaryComponentTick.GetPrerequisites().ContainsByPredicate(
            [&](const FTickPrerequisite &item) { return item.PrerequisiteTickFunction == &mesh.PrimaryComponentTick; });
    };
    TestTrue(TEXT("The effect ticks after the mesh it reads"), waits(*one.Effect, *one.Mesh));
    TestFalse(TEXT("and not after the other character's"), waits(*one.Effect, *two.Mesh));

    // Another list while it plays; a bone is as good as a socket. The missing name is looked for again, and said once.
    one.Effect->SetBoneSlot(TEXT("Bullets"), TEXT("Foot_*, ") + root.ToString());
    step(1);
    follows(one, 0, TEXT("Foot_L"), TEXT("Changed, in the next frame"));
    step(40);
    follows(one, 0, TEXT("Foot_L"), TEXT("Changed"));
    follows(one, 1, TEXT("Foot_R"), TEXT("Changed"));
    follows(one, 2, *root.ToString(), TEXT("Changed"));
    follows(two, 0, TEXT("Foot_L"), TEXT("Unchanged"));

    // An effect that brings its own list, "hand_l, hand_r; foot_l, foot_r", on a component that says nothing. Then it has a list.
    TArray<uint8> ownBytes;
    auto *ownPackage = NewObject<ULiberaSpawnableAsset>();
    if (!TestTrue(TEXT("Read the package with a list"), FFileHelper::LoadFileToArray(ownBytes, *FPaths::Combine(directory, TEXT("bone-list.lfxp")))) ||
        !TestEqual(TEXT("Accept the package with a list"), ownPackage->SetPackageBytes(ownBytes), ELiberaRuntimeResult::Ok))
        return false;
    auto own = MakeBoneSlotCharacter(*world, *skeletal, *ownPackage, FTransform(FRotator(0, 45, 0), FVector(0, 300, 0)), FString());
    if (!TestEqual(TEXT("Play the effect with a list"), own.Effect->Restart(), ELiberaRuntimeResult::Ok)) return false;
    const auto ownStep = [&]
    {
        own.Effect->TickComponent(1.0f / 60, LEVELTICK_All, &own.Effect->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
    };
    ownStep();
    follows(own, 0, TEXT("Hand_L"), TEXT("Own list"));
    follows(own, 3, TEXT("Foot_R"), TEXT("Own list"));
    follows(own, 4, nullptr, TEXT("Own list"));
    TestTrue(TEXT("It ticks after its mesh too"), waits(*own.Effect, *own.Mesh));
    own.Effect->SetBoneSlot(TEXT("Bullets"), TEXT("Foot_R"));
    ownStep();
    follows(own, 0, TEXT("Foot_R"), TEXT("List of the component"));
    follows(own, 1, nullptr, TEXT("List of the component"));

    // Rotation and Velocity: here particle n is at point n, and then at the offset (forward 1, right 0.25, up 0.5) turned with
    // the point, and a tenth of its velocity. Relative (bone-turn): the turn of the bone since its rest pose, for a socket too.
    // Absolute (bone-axes): the axes of the bone or of the socket itself. The numbers of the relative one are the same in Unity
    // and Godot.
    if (!TestTrue(TEXT("Read the system id of the turns"), FFileHelper::LoadFileToString(systemText, *FPaths::Combine(directory, TEXT("bone-turn.system.txt")))) ||
        !TestTrue(TEXT("Parse the system id of the turns"), FGuid::Parse(systemText.TrimStartAndEnd(), system)))
        return false;
    for (const auto absolute : {false, true})
    {
        TArray<uint8> turnBytes;
        auto *turnPackage = NewObject<ULiberaSpawnableAsset>();
        if (!TestTrue(TEXT("Read the package with turns"),
                      FFileHelper::LoadFileToArray(turnBytes, *FPaths::Combine(directory, absolute ? TEXT("bone-axes.lfxp") : TEXT("bone-turn.lfxp")))) ||
            !TestEqual(TEXT("Accept the package with turns"), turnPackage->SetPackageBytes(turnBytes), ELiberaRuntimeResult::Ok))
            return false;
        const auto rootText = root.ToString();
        auto character = MakeBoneSlotCharacter(*world, *skeletal, *turnPackage, FTransform(FRotator(0, 60, 0), FVector(0, -300, 0)),
                                               TEXT("Hand_L, Hand_R, ") + rootText);
        if (!TestEqual(TEXT("Play the effect with turns"), character.Effect->Restart(), ELiberaRuntimeResult::Ok)) return false;
        const auto advance = [&]
        {
            character.Effect->TickComponent(1.0f / 60, LEVELTICK_All, &character.Effect->PrimaryComponentTick);
            FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, 1.0f / 60);
        };
        const auto turned = [&](const FVector &relative, const FVector &moved, const TCHAR *what)
        {
            const TCHAR *points[] = {TEXT("Hand_L"), TEXT("Hand_R"), *rootText};
            for (auto point = 0; point < 3; ++point)
            {
                const auto axes = character.Mesh->GetSocketTransform(points[point]).TransformVectorNoScale(FVector(1, 0.25, 0.5));
                follows(character, point, points[point], what,
                        moved + (absolute ? character.Effect->GetComponentTransform().InverseTransformVectorNoScale(axes) : relative));
            }
        };
        advance();
        turned(FVector(1, 0.25, 0.5), FVector::ZeroVector, absolute ? TEXT("Absolute, rest pose") : TEXT("Relative, rest pose"));
        const auto rest = character.Mesh->GetBoneTransformByName(root, EBoneSpaces::ComponentSpace);
        character.Mesh->SetBoneTransformByName(
            root, FTransform(FQuat(FVector::UpVector, UE_HALF_PI) * rest.GetRotation(), rest.GetLocation(), rest.GetScale3D()), EBoneSpaces::ComponentSpace);
        character.Mesh->RefreshBoneTransforms();
        // The second step has no velocity any more.
        advance();
        advance();
        turned(FVector(-0.25, 1, 0.5), FVector::ZeroVector, absolute ? TEXT("Absolute, turned") : TEXT("Relative, turned"));
        // The character moves 0.6 m in a sixtieth of a second: 36 metres a second, of which a tenth is seen.
        character.Actor->AddActorWorldOffset(FVector(60, 0, 0));
        advance();
        turned(FVector(-0.25, 1, 0.5), character.Effect->GetComponentTransform().InverseTransformVectorNoScale(FVector(3.6, 0, 0)),
               absolute ? TEXT("Absolute, moving") : TEXT("Relative, moving"));
        TestTrue(FString::Printf(TEXT("No error (%s)"), *character.Effect->LastError), character.Effect->LastError.IsEmpty());
        character.Effect->Stop();
    }
    for (auto *effect : {one.Effect, two.Effect, own.Effect})
    {
        TestTrue(FString::Printf(TEXT("No error (%s)"), *effect->LastError), effect->LastError.IsEmpty());
        effect->Stop();
    }
    TestFalse(TEXT("A stopped effect no longer waits for the mesh"), waits(*one.Effect, *one.Mesh));
    return !HasAnyErrors();
}
#endif
