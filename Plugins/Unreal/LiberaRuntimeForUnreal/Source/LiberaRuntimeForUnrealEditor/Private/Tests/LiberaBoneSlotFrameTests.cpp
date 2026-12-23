#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaTestSkip.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Particles/LbCpuParticles.h"
#include "liberafx/engine/PointSets/LbPointSet.h"

// #165 a character that walks, in real frames of a game world: after each frame the particles are compared with the bones
// themselves, in the pose of that very frame. Position alone, then Rotation (relative and absolute) and Velocity; the mesh
// ticks before, during and after physics. Libera.Runtime.BoneSlot has the rules of the list, with a pose set by hand.
// Printed and not checked (OBS lines): a ragdoll, whose bones physics moves after the animation, and points on the skin of the
// mesh (Skeletal Mesh Point Set). Fixtures: `CommentImageSmokeTests --point-set-fixtures <new dir>`.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaBoneSlotFrameTest, "Libera.Runtime.BoneSlotFrames",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace liberafx
{
struct SpawnableHostTestAccess
{
    static std::shared_ptr<const point_set::PointSet> Set(const SpawnableHost &host, const std::string &key) { return host.sharedPointSet(key); }
};
}

namespace LiberaBoneSlotFrames
{
constexpr auto kLbWalkStep = 1.0f / 60;
constexpr const TCHAR *kLbWalkFolder = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/");
const FName kLbWalkBones[] = {TEXT("foot_r"), TEXT("hand_l"), TEXT("head")};
constexpr auto kLbWalkBoneCount = 3;
enum class EBoneWalkMesh : uint8 { PrePhysics, DuringPhysics, PostPhysics, Ragdoll };
constexpr const TCHAR *kLbWalkMeshes[] = {TEXT("mesh before physics"), TEXT("mesh during physics"), TEXT("mesh after physics"), TEXT("ragdoll")};

// A world with a character that walks on, and an effect on it that is neither at the mesh nor turned like it.
struct FBoneWalkStage
{
    UWorld *World = nullptr;
    AActor *Actor = nullptr;
    USkeletalMeshComponent *Mesh = nullptr;
    ULiberaEffectComponent *Effect = nullptr;
    ULiberaSpawnableComponent *Playback = nullptr;

    FBoneWalkStage()
    {
        auto init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(true)
            .CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(true).SetTransactional(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->InitializeActorsForPlay(FURL());
        World->GetWorldSettings()->NotifyBeginPlay();
    }

    ~FBoneWalkStage()
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
        FlushRenderingCommands();
    }

    ELiberaRuntimeResult Play(USkeletalMesh &character, UAnimSequence &walk, ULiberaSpawnableAsset &package, bool bones, EBoneWalkMesh order)
    {
        Actor = World->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(root);
        root->RegisterComponent();
        Actor->SetActorTransform(FTransform(FRotator(0, 30, 0), FVector(100, 200, 50)));
        auto *camera = NewObject<UCameraComponent>(Actor);
        camera->RegisterComponent();
        Mesh = NewObject<USkeletalMeshComponent>(Actor);
        Mesh->SetSkeletalMesh(&character);
        Mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Mesh->SetupAttachment(root);
        Mesh->SetRelativeRotation(FRotator(0, -90, 0));
        Actor->AddInstanceComponent(Mesh);
        if (order == EBoneWalkMesh::DuringPhysics) Mesh->PrimaryComponentTick.TickGroup = TG_DuringPhysics;
        if (order == EBoneWalkMesh::PostPhysics) Mesh->PrimaryComponentTick.TickGroup = TG_PostPhysics;
        Mesh->RegisterComponent();
        Mesh->PlayAnimation(&walk, true);
        Effect = NewObject<ULiberaEffectComponent>(Actor);
        Effect->SetAutoActivate(false);
        Effect->Package = &package;
        Effect->EffectAxes = FIntVector(2, 3, 1);
        Effect->HostUnitsPerMetre = 100;
        Effect->EffectCameraOverride = camera;
        Effect->SetupAttachment(root);
        Effect->SetRelativeLocationAndRotation(FVector(10, 20, 30), FRotator(15, 40, 0));
        Effect->RegisterComponent();
        if (bones) Effect->SetBoneSlot(TEXT("Bullets"), TEXT("foot_r, hand_l, head"), Mesh);
        const auto result = Effect->Restart();
        Playback = Actor->FindComponentByClass<ULiberaSpawnableComponent>();
        // The effect is now first in the engine's lists: without a rule it would tick first.
        Mesh->SetComponentTickEnabled(false);
        Mesh->SetComponentTickEnabled(true);
        if (order == EBoneWalkMesh::Ragdoll)
        {
            Mesh->SetCollisionProfileName(TEXT("Ragdoll"));
            Mesh->SetSimulatePhysics(true);
            Mesh->SetAllBodiesSimulatePhysics(true);
            Mesh->WakeAllRigidBodies();
        }
        return result;
    }

    void Frame()
    {
        // The character walks on, so that a bone has the speed of its pose and that of the character.
        Actor->AddActorWorldOffset(FVector(1.5, 0.5, 0));
        ++GFrameCounter; // a tick function runs once per engine frame
        World->Tick(LEVELTICK_All, kLbWalkStep);
        World->SendAllEndOfFrameUpdates();
    }

    // Metres in the axes of the effect's component. False without a particle for the point.
    bool Particle(const FGuid &system, int32 point, FVector &out) const
    {
        liberafx::CpuParticleSnapshot snapshots[16];
        SIZE_T count = 0;
        if (!Playback || Playback->ReadCpuParticleBatch(FGuid(), 0, system, 0, snapshots, nullptr, UE_ARRAY_COUNT(snapshots), count) != ELiberaRuntimeResult::Ok)
            return false;
        for (SIZE_T index = 0; index < count; ++index)
        {
            const auto &particle = snapshots[index];
            if (particle.id != static_cast<uint64>(point) + 1) continue;
            out = FVector(particle.position[2], particle.position[0], particle.position[1]);
            return particle.size[0] > 0;
        }
        return false;
    }
};

FString PoseVerdict(double moved, double same, double late)
{
    return FString::Printf(TEXT("%s; it moves up to %.3f cm a frame; largest distance to the pose of this frame %.3f cm, of the frame before %.3f cm"),
        moved < 0.05 ? TEXT("NO MOTION") : same < 0.02 ? TEXT("same frame") : late < 0.02 ? TEXT("ONE FRAME LATE") : TEXT("OTHER"), moved, same, late);
}
}

bool FLiberaBoneSlotFrameTest::RunTest(const FString &)
{
    using namespace LiberaBoneSlotFrames;
    FString directory;
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaPointSetFixtures="), directory))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaPointSetFixtures"));
    const auto character = TStrongObjectPtr<USkeletalMesh>(LoadObject<USkeletalMesh>(nullptr, *(FString(kLbWalkFolder) + TEXT("TutorialTPP.TutorialTPP"))));
    const auto walk = TStrongObjectPtr<UAnimSequence>(LoadObject<UAnimSequence>(nullptr, *(FString(kLbWalkFolder) + TEXT("Tutorial_Walk_Fwd.Tutorial_Walk_Fwd"))));
    if (!TestNotNull(TEXT("Character"), character.Get()) || !TestNotNull(TEXT("Walk"), walk.Get())) return false;
    const auto package = [&](const TCHAR *name) -> TStrongObjectPtr<ULiberaSpawnableAsset>
    {
        TArray<uint8> bytes;
        auto *asset = NewObject<ULiberaSpawnableAsset>();
        if (!TestTrue(name, FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(directory, FString(name) + TEXT(".lfxp")))) ||
            !TestEqual(name, asset->SetPackageBytes(bytes), ELiberaRuntimeResult::Ok))
            return nullptr;
        return TStrongObjectPtr<ULiberaSpawnableAsset>(asset);
    };
    const auto systemOf = [&](const TCHAR *name, FGuid &out)
    {
        FString text;
        return TestTrue(name, FFileHelper::LoadFileToString(text, *FPaths::Combine(directory, name)) && FGuid::Parse(text.TrimStartAndEnd(), out));
    };
    FGuid slotSystem, turnSystem;
    const auto slot = package(TEXT("bone-slot")), relative = package(TEXT("bone-turn")), absolute = package(TEXT("bone-axes")), skin = package(TEXT("walk-mesh"));
    if (!slot || !relative || !absolute || !skin || !systemOf(TEXT("bone-slot.system.txt"), slotSystem) || !systemOf(TEXT("bone-turn.system.txt"), turnSystem))
        return false;
    // Where the bind pose has the bones, from the matrices that the renderer skins with.
    FQuat rest[kLbWalkBoneCount]{FQuat::Identity, FQuat::Identity, FQuat::Identity};
    for (auto bone = 0; bone < kLbWalkBoneCount; ++bone)
    {
        const auto index = character->GetRefSkeleton().FindBoneIndex(kLbWalkBones[bone]);
        if (!TestTrue(TEXT("The character has ") + kLbWalkBones[bone].ToString(), index != INDEX_NONE)) return false;
        rest[bone] = FTransform(FMatrix(character->GetRefBasesInvMatrix()[index]).Inverse()).GetRotation();
    }

    // Checked: every frame, every bone. `turns`: the particle is at the offset (forward 1, right 0.25, up 0.5) turned with the
    // bone, plus a tenth of its velocity.
    const auto offset = FVector(1, 0.25, 0.5);
    const auto walks = [&](const TCHAR *what, ULiberaSpawnableAsset &asset, const FGuid &system, bool turns, bool own, EBoneWalkMesh order)
    {
        const auto name = FString::Printf(TEXT("%s, %s"), what, kLbWalkMeshes[static_cast<int32>(order)]);
        FBoneWalkStage stage;
        if (!TestEqual(name + TEXT(": play"), stage.Play(*character, *walk, asset, true, order), ELiberaRuntimeResult::Ok)) return;
        FVector before[kLbWalkBoneCount]{FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector};
        FQuat turnedBefore[kLbWalkBoneCount]{FQuat::Identity, FQuat::Identity, FQuat::Identity};
        auto largest = 0.0, moved = 0.0, turned = 0.0, fastest = 0.0;
        for (auto frame = 0; frame < 45; ++frame)
        {
            stage.Frame();
            const auto place = stage.Effect->GetComponentTransform();
            for (auto bone = 0; bone < kLbWalkBoneCount; ++bone)
            {
                const auto world = stage.Mesh->GetBoneTransform(kLbWalkBones[bone], RTS_World);
                const auto velocity = (world.GetLocation() - before[bone]) / 100 / kLbWalkStep;
                const auto now = stage.Mesh->GetBoneTransform(kLbWalkBones[bone], RTS_Component).GetRotation();
                auto expected = place.InverseTransformPosition(world.GetLocation()) / 100;
                if (turns)
                {
                    const auto toWorld = stage.Mesh->GetComponentQuat();
                    const auto since = toWorld * now * rest[bone].Inverse() * toWorld.Inverse(); // the turn since the bind pose
                    const auto axes = own ? world.GetRotation().RotateVector(offset) : since.RotateVector(place.GetRotation().RotateVector(offset));
                    expected += place.GetRotation().UnrotateVector(axes) + place.GetRotation().UnrotateVector(velocity) * 0.1;
                }
                if (frame >= 5) // the walk and the effect have started
                {
                    auto got = FVector::ZeroVector;
                    if (!stage.Particle(system, bone, got))
                    {
                        AddError(FString::Printf(TEXT("%s: frame %d: no particle for %s (%s)"), *name, frame, *kLbWalkBones[bone].ToString(), *stage.Effect->LastError));
                        return;
                    }
                    const auto distance = FVector::Distance(got, expected);
                    largest = FMath::Max(largest, distance);
                    moved = FMath::Max(moved, FVector::Distance(world.GetLocation(), before[bone]) / 100);
                    turned = FMath::Max(turned, FMath::RadiansToDegrees(now.AngularDistance(turnedBefore[bone])));
                    fastest = FMath::Max(fastest, velocity.Size());
                    if (distance > 0.001)
                    {
                        AddError(FString::Printf(TEXT("%s: frame %d: %s wants %s, got %s: %.4f m apart; the bone moved %.4f m in this frame"), *name, frame,
                            *kLbWalkBones[bone].ToString(), *expected.ToString(), *got.ToString(), distance, FVector::Distance(world.GetLocation(), before[bone]) / 100));
                        return;
                    }
                }
                before[bone] = world.GetLocation();
                turnedBefore[bone] = now;
            }
        }
        // Otherwise a pose that is a frame late, or a rotation or velocity that is not there, would pass too.
        TestTrue(FString::Printf(TEXT("%s: the bones move (%.4f m, %.2f degrees a frame, %.2f m/s)"), *name, moved, turned, fastest),
            moved > 0.02 && turned > 1 && fastest > 1);
        AddInfo(FString::Printf(TEXT("%s: 40 frames, at most %.6f m from the bone; it moves %.4f m and turns %.2f degrees a frame, %.2f m/s"), *name, largest, moved, turned, fastest));
    };
    for (const auto order : {EBoneWalkMesh::PrePhysics, EBoneWalkMesh::DuringPhysics, EBoneWalkMesh::PostPhysics})
    {
        walks(TEXT("Position"), *slot, slotSystem, false, false, order);
        walks(TEXT("Relative"), *relative, turnSystem, true, false, order);
        walks(TEXT("Absolute"), *absolute, turnSystem, true, true, order);
    }

    // Printed: whose pose is it when physics moves the bones after the animation?
    {
        FBoneWalkStage stage;
        if (TestEqual(TEXT("Ragdoll: play"), stage.Play(*character, *walk, *slot, true, EBoneWalkMesh::Ragdoll), ELiberaRuntimeResult::Ok))
        {
            auto before = FVector::ZeroVector;
            auto same = 0.0, late = 0.0, moved = 0.0;
            for (auto frame = 0; frame < 25; ++frame)
            {
                stage.Frame();
                const auto now = stage.Mesh->GetBoneTransform(kLbWalkBones[0], RTS_World).GetLocation();
                auto got = FVector::ZeroVector;
                if (stage.Particle(slotSystem, 0, got) && frame >= 5)
                {
                    got = stage.Effect->GetComponentTransform().TransformPosition(got * 100);
                    same = FMath::Max(same, FVector::Distance(got, now));
                    late = FMath::Max(late, FVector::Distance(got, before));
                    moved = FMath::Max(moved, FVector::Distance(now, before));
                }
                before = now;
            }
            AddInfo(TEXT("OBS: bone slot, ragdoll: ") + PoseVerdict(moved, same, late));
        }
    }

    // Printed: the vertex that hangs on the foot the most, in the space of the mesh, as the effect got it.
    for (const auto order : {EBoneWalkMesh::PrePhysics, EBoneWalkMesh::DuringPhysics, EBoneWalkMesh::PostPhysics, EBoneWalkMesh::Ragdoll})
    {
        const auto name = FString::Printf(TEXT("points on the skin, %s"), kLbWalkMeshes[static_cast<int32>(order)]);
        FBoneWalkStage stage;
        if (!TestEqual(name + TEXT(": play"), stage.Play(*character, *walk, *skin, false, order), ELiberaRuntimeResult::Ok) ||
            !TestNotNull(name + TEXT(": playback"), stage.Playback) || !TestEqual(name + TEXT(": one mesh"), stage.Playback->PointSetMeshBakes.Num(), 1))
            continue;
        const auto &bake = stage.Playback->PointSetMeshBakes[0];
        const auto foot = stage.Mesh->GetBoneIndex(kLbWalkBones[0]);
        auto vertex = int32{INDEX_NONE};
        auto best = -1.0f;
        for (auto index = 0; index < bake.Bones.Num(); ++index)
            if (bake.Bones[index] == foot && bake.Weights[index] > best)
            {
                best = bake.Weights[index];
                vertex = index / 4;
            }
        if (!TestTrue(name + TEXT(": a vertex hangs on the foot"), vertex != INDEX_NONE)) continue;
        auto before = FVector::ZeroVector;
        auto same = 0.0, late = 0.0, moved = 0.0;
        for (auto frame = 0; frame < 25; ++frame)
        {
            stage.Frame();
            const auto *at = bake.Vertices.GetData() + vertex * 18;
            auto now = FVector::ZeroVector;
            auto total = 0.0;
            for (auto corner = vertex * 4; corner < vertex * 4 + 4; ++corner)
            {
                const auto matrix = FMatrix(character->GetRefBasesInvMatrix()[bake.Bones[corner]]) *
                    stage.Mesh->GetComponentSpaceTransforms()[bake.Bones[corner]].ToMatrixWithScale();
                now += matrix.TransformPosition(FVector(at[0], at[1], at[2])) * bake.Weights[corner];
                total += bake.Weights[corner];
            }
            now /= total;
            auto unused = FVector4{};
            auto width = int32{};
            stage.Playback->ReadRootValue(FGuid::NewGuid(), unused, width); // waits for an advance in flight
            const auto *host = stage.Playback->GetNativeHostForFields();
            const auto names = host ? host->pointSetSkinnedMeshIdentities() : std::vector<std::string>{};
            const auto set = names.empty() ? nullptr : liberafx::SpawnableHostTestAccess::Set(*host, names[0]);
            auto location = liberafx::point_set::Location{};
            location.index = static_cast<uint32>(vertex);
            double lanes[4] = {};
            if (!set || set->read(location, 0, lanes) != liberafx::Result::Ok)
            {
                AddError(name + TEXT(": the effect has no points"));
                break;
            }
            const auto got = FVector(lanes[2], lanes[0], lanes[1]) * 100;
            if (frame >= 5)
            {
                same = FMath::Max(same, FVector::Distance(got, now));
                late = FMath::Max(late, FVector::Distance(got, before));
                moved = FMath::Max(moved, FVector::Distance(now, before));
            }
            before = now;
        }
        AddInfo(TEXT("OBS: ") + name + TEXT(": ") + PoseVerdict(moved, same, late));
    }
    return !HasAnyErrors();
}
#endif
