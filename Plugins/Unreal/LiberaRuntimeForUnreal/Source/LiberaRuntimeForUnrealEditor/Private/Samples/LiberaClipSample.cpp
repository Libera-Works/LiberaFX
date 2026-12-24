#include "Samples/LiberaClipSample.h"

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/LiberaEffectNotifies.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/Skeleton.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerStart.h"
#include "LiberaSpawnableAsset.h"
#include "Materials/MaterialInstanceConstant.h"

namespace LiberaClipSample_detail
{
#define LB_CHARACTER TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/")
constexpr auto kLbSwingLength = 1.4f;
constexpr auto kLbSwingFrom = 0.42f; // the range of the trail
constexpr auto kLbSwingTo = 0.62f;
constexpr auto kLbBladeLength = 90.0; // cm; the effect is made for 0.9 m
constexpr auto kLbGrip = 14.0;
constexpr auto kLbGroundSide = 2 * 40.0; // m, from the middle to each edge 40

// A bone in the space of the character, from the transform of each bone to its parent.
static FTransform placeOf(const FReferenceSkeleton& skeleton, int32 bone, TFunctionRef<FTransform(int32)> toParent)
{
    auto place = FTransform::Identity;
    for (; bone != INDEX_NONE; bone = skeleton.GetParentIndex(bone)) place *= toParent(bone);
    return place;
}

// A bone without a track keeps its reference pose.
static FTransform poseOf(const UAnimSequence& animation, int32 bone, int32 frame)
{
    const auto& skeleton = animation.GetSkeleton()->GetReferenceSkeleton();
    const auto* model = animation.GetDataModel();
    return placeOf(skeleton, bone, [&](int32 at)
    {
        const auto name = skeleton.GetBoneName(at);
        return model->IsValidBoneTrackName(name) ? model->GetBoneTrackTransform(name, frame) : skeleton.GetRefBonePose()[at];
    });
}

// The character looks along +Y, and its right side is -X. Yaw 0 is straight ahead, positive to its right; pitch 90 is up.
static FVector toward(double yaw, double pitch)
{
    const auto angle = FMath::DegreesToRadians(yaw);
    const auto rise = FMath::DegreesToRadians(pitch);
    return FVector(-FMath::Sin(angle) * FMath::Cos(rise), FMath::Cos(angle) * FMath::Cos(rise), FMath::Sin(rise));
}

static FQuat around(double yaw) { return FQuat(FVector::UpVector, FMath::DegreesToRadians(yaw)); }

static double smooth(double from, double to, double at) { return FMath::SmoothStep(from, to, at); }

// Where a limb points in the stance before and after the swing.
struct FLimb
{
    const TCHAR* Bone;
    const TCHAR* Next;
    double Yaw;
    double Pitch;
};
constexpr FLimb kLbLegs[]{
    {TEXT("thigh_l"), TEXT("calf_l"), -30, -70}, {TEXT("calf_l"), TEXT("foot_l"), -110, -76},
    {TEXT("thigh_r"), TEXT("calf_r"), 75, -70}, {TEXT("calf_r"), TEXT("foot_r"), 140, -76}};
constexpr FLimb kLbLeftArm[]{
    {TEXT("upperarm_l"), TEXT("lowerarm_l"), -55, -48}, {TEXT("lowerarm_l"), TEXT("hand_l"), 15, -5}};
constexpr FLimb kLbSwordArm[]{
    {TEXT("upperarm_r"), TEXT("lowerarm_r"), 60, -55}, {TEXT("lowerarm_r"), TEXT("hand_r"), 15, -12}, {TEXT("hand_r"), TEXT("middle_01_r"), 0, 5}};

// A level swing from the right to the left. Every angle is made here, on the reference pose of the skeleton. Only the bones that it
// turns have a track, so the sample holds no copy of an animation of the engine.
static bool bakeSwing(UAnimSequence& swing, FTransform& blade)
{
    const auto& skeleton = swing.GetSkeleton()->GetReferenceSkeleton();
    const auto& reference = skeleton.GetRefBonePose();
    for (const auto* name : {TEXT("pelvis"), TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"), TEXT("thigh_r"),
        TEXT("calf_r"), TEXT("foot_r"), TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"), TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"), TEXT("middle_01_r")})
        if (skeleton.FindBoneIndex(name) == INDEX_NONE) return false;
    const auto rest = [&](int32 bone) { return placeOf(skeleton, bone, [&](int32 at) { return reference[at]; }); };
    struct FTrack
    {
        TArray<FVector> Places;
        TArray<FQuat> Turns;
        TArray<FVector> Scales;
    };
    TMap<int32, FTrack> tracks;
    const auto count = FMath::RoundToInt32(kLbSwingLength * 60) + 1;
    for (auto frame = 0; frame < count; ++frame)
    {
        const auto time = frame / 60.0;
        const auto weight = smooth(0, 0.3, time) * (1 - smooth(0.95, 1.35, time));
        const auto arm = FMath::Lerp(118.0, -72.0, FMath::Pow(smooth(0.36, 0.66, time), 0.9));
        const auto body = weight * FMath::Lerp(32.0, -30.0, smooth(0.34, 0.68, time));

        TMap<int32, FTransform> turned; // to the parent
        const auto now = [&](int32 bone)
        {
            return placeOf(skeleton, bone, [&](int32 at) { const auto* own = turned.Find(at); return own ? *own : reference[at]; });
        };
        const auto put = [&](int32 bone, const FTransform& place) { turned.Add(bone, place.GetRelativeTransform(now(skeleton.GetParentIndex(bone)))); };
        const auto turn = [&](int32 bone, const FQuat& rotation)
        {
            auto place = now(bone);
            place.SetRotation(rotation.GetNormalized());
            put(bone, place);
        };
        const auto along = [&](const FLimb& limb)
        {
            const auto place = rest(skeleton.FindBoneIndex(limb.Bone));
            return (rest(skeleton.FindBoneIndex(limb.Next)).GetLocation() - place.GetLocation()).GetSafeNormal();
        };
        const auto pointed = [&](const FLimb& limb, const FVector& direction)
        {
            return FQuat::FindBetweenNormals(along(limb), direction) * rest(skeleton.FindBoneIndex(limb.Bone)).GetRotation();
        };

        // The bent legs are shorter: the hips come down by that, so the feet stay on the ground.
        auto lower = 0.0;
        for (auto limb = 2; limb < 4; ++limb)
        {
            const auto length = (rest(skeleton.FindBoneIndex(kLbLegs[limb].Next)).GetLocation() - rest(skeleton.FindBoneIndex(kLbLegs[limb].Bone)).GetLocation()).Size();
            lower += length * (toward(0, kLbLegs[limb].Pitch).Z - along(kLbLegs[limb]).Z);
        }
        const auto pelvis = skeleton.FindBoneIndex(TEXT("pelvis"));
        auto hips = rest(pelvis);
        hips.AddToTranslation(FVector(0, 0, -lower));
        put(pelvis, hips);
        for (const auto& limb : kLbLegs) turn(skeleton.FindBoneIndex(limb.Bone), pointed(limb, toward(limb.Yaw, limb.Pitch)));
        for (const auto& [name, out] : {TPair<const TCHAR*, double>(TEXT("foot_l"), -10), TPair<const TCHAR*, double>(TEXT("foot_r"), 30)})
            turn(skeleton.FindBoneIndex(name), around(out) * rest(skeleton.FindBoneIndex(name)).GetRotation());

        for (const auto* name : {TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03")})
        {
            const auto bone = skeleton.FindBoneIndex(name);
            turn(bone, around(body / 3) * now(bone).GetRotation());
        }
        for (const auto& limb : kLbLeftArm) turn(skeleton.FindBoneIndex(limb.Bone), around(body) * pointed(limb, toward(limb.Yaw, limb.Pitch)));
        auto lag = 0.0;
        for (const auto& limb : kLbSwordArm)
        {
            // Turned level first and around the vertical axis then, so the hand does not roll while it swings.
            const auto swung = around(arm + lag) * pointed(limb, toward(0, 0));
            turn(skeleton.FindBoneIndex(limb.Bone), FQuat::Slerp(pointed(limb, toward(limb.Yaw, limb.Pitch)), swung, weight));
            lag = lag == 0 ? 10 : 16;
        }
        if (frame == FMath::RoundToInt32(0.5 * 60))
        {
            const auto hand = now(skeleton.FindBoneIndex(TEXT("hand_r")));
            const auto edge = toward(arm + lag, 0);
            blade = FTransform(FRotationMatrix::MakeFromXZ(edge, FVector::UpVector).ToQuat(), hand.GetLocation() + edge * (kLbGrip + kLbBladeLength / 2)).GetRelativeTransform(hand);
        }
        for (const auto& [bone, place] : turned)
        {
            auto& track = tracks.FindOrAdd(bone);
            track.Places.Add(place.GetLocation());
            track.Turns.Add(place.GetRotation());
            track.Scales.Add(place.GetScale3D());
        }
    }

    auto& controller = swing.GetController();
    controller.InitializeModel();
    controller.OpenBracket(FText::FromString(TEXT("Swing")), false);
    controller.SetFrameRate(FFrameRate(60, 1), false);
    controller.SetNumberOfFrames(count - 1, false);
    for (const auto& [bone, track] : tracks)
    {
        controller.AddBoneCurve(skeleton.GetBoneName(bone), false);
        controller.SetBoneTrackKeys(skeleton.GetBoneName(bone), track.Places, track.Turns, track.Scales, false);
    }
    controller.NotifyPopulated();
    controller.CloseBracket(false);
    return true;
}

// The frames where a foot comes down: it is farthest ahead there, once in each time that it is ahead of the body. A walk may hold
// more than one cycle, and its end goes on with its beginning.
static TArray<int32> stepsOf(const UAnimSequence& walk, int32 foot, int32 body)
{
    const auto count = walk.GetDataModel()->GetNumberOfFrames(); // the frame after the last one is the first again
    TArray<double> ahead;
    for (auto frame = 0; frame < count; ++frame)
        ahead.Add(poseOf(walk, foot, frame).GetLocation().Y - poseOf(walk, body, frame).GetLocation().Y);
    TArray<int32> steps;
    const auto start = ahead.IndexOfByPredicate([](double at) { return at <= 0; });
    if (start == INDEX_NONE) return steps;
    int32 best = INDEX_NONE;
    for (auto index = 1; index <= count; ++index)
    {
        const auto frame = (start + index) % count;
        if (ahead[frame] > 0)
        {
            if (best == INDEX_NONE || ahead[frame] > ahead[best]) best = frame;
        }
        else if (best != INDEX_NONE)
        {
            steps.Add(best);
            best = INDEX_NONE;
        }
    }
    return steps;
}

template<class T> static T* shipped(const TCHAR* name)
{
    return LoadObject<T>(nullptr, *FString::Printf(TEXT("%s%s.%s"), FLiberaClipSample::Folder, name, name));
}

static UAnimMontage* makeMontage(UObject* home, const TCHAR* name, UAnimSequence* animation)
{
    auto* montage = NewObject<UAnimMontage>(home, name, RF_Public | RF_Standalone);
    montage->SetSkeleton(animation->GetSkeleton());
    if (montage->SlotAnimTracks.IsEmpty()) montage->AddSlot(FAnimSlotGroup::DefaultSlotName);
    FAnimSegment segment;
    segment.SetAnimReference(animation, true);
    montage->SlotAnimTracks[0].AnimTrack.AnimSegments = {segment};
    montage->SetCompositeLength(animation->GetPlayLength());
    montage->BlendIn.SetBlendTime(0);
    montage->BlendOut.SetBlendTime(0);
    montage->AddAnimCompositeSection(TEXT("Default"), 0);
    montage->CompositeSections[0].NextSectionName = TEXT("Default"); // over and over
    montage->AnimNotifyTracks.Add(FAnimNotifyTrack(TEXT("Effects"), FLinearColor::White));
    return montage;
}
}

bool FLiberaClipSample::Make(const FHome& Home, ULiberaSpawnableAsset* Trail, ULiberaSpawnableAsset* Dust)
{
    using namespace LiberaClipSample_detail;
    Mesh = LoadObject<USkeletalMesh>(nullptr, LB_CHARACTER TEXT("TutorialTPP.TutorialTPP"));
    auto* walk = LoadObject<UAnimSequence>(nullptr, LB_CHARACTER TEXT("Tutorial_Walk_Fwd.Tutorial_Walk_Fwd"));
    if (!Mesh || !walk) return false;

    Swing = NewObject<UAnimSequence>(Home(TEXT("AS_Swing")), TEXT("AS_Swing"), RF_Public | RF_Standalone);
    Swing->SetSkeleton(walk->GetSkeleton());
    if (!bakeSwing(*Swing, Blade)) return false;

    // Dark, so that the dust shows.
    auto* ground = NewObject<UMaterialInstanceConstant>(Home(TEXT("MI_Ground")), TEXT("MI_Ground"), RF_Public | RF_Standalone);
    ground->SetParentEditorOnly(LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")));
    ground->SetVectorParameterValueEditorOnly(FName(TEXT("Color")), FLinearColor(0.02f, 0.017f, 0.014f));
    ground->PostEditChange();
    Ground = ground;

    SwingMontage = makeMontage(Home(TEXT("AM_Swing")), TEXT("AM_Swing"), Swing);
    auto* range = NewObject<ULiberaTimedEffectNotifyState>(SwingMontage);
    range->Package = Trail;
    range->Place.Socket = TEXT("hand_r");
    range->Place.Location = Blade.GetLocation();
    range->Place.Rotation = Blade.Rotator();
    auto& swinging = SwingMontage->Notifies.AddDefaulted_GetRef();
    swinging.NotifyName = TEXT("Blade trail");
    swinging.NotifyStateClass = range;
    swinging.Link(SwingMontage, kLbSwingFrom);
    swinging.SetDuration(kLbSwingTo - kLbSwingFrom);
    swinging.EndLink.Link(SwingMontage, kLbSwingTo);
    SwingMontage->RefreshCacheData();

    WalkMontage = makeMontage(Home(TEXT("AM_Walk")), TEXT("AM_Walk"), walk);
    const auto& bones = walk->GetSkeleton()->GetReferenceSkeleton();
    TArray<TPair<int32, int32>> steps; // the frame and the foot, in the order of the walk
    for (const auto* name : {TEXT("ball_l"), TEXT("ball_r")})
    {
        const auto foot = bones.FindBoneIndex(name);
        for (const auto frame : stepsOf(*walk, foot, bones.FindBoneIndex(TEXT("pelvis")))) steps.Emplace(frame, foot);
    }
    steps.Sort();
    if (steps.IsEmpty()) return false;
    for (const auto& [down, foot] : steps)
    {
        const auto place = poseOf(*walk, foot, down).GetLocation();
        auto* step = NewObject<ULiberaEffectNotify>(WalkMontage);
        step->Package = Dust;
        step->Place.bAttached = false;
        step->Place.Location = FVector(place.X, place.Y - 10, 0); // on the ground, a little behind the toes
        auto& event = WalkMontage->Notifies.AddDefaulted_GetRef();
        event.NotifyName = TEXT("Footstep");
        event.Notify = step;
        event.Link(WalkMontage, walk->GetDataModel()->GetFrameRate().AsSeconds(down));
    }
    WalkMontage->RefreshCacheData();
    return true;
}

bool FLiberaClipSample::Load(ULiberaSpawnableAsset*& Trail, ULiberaSpawnableAsset*& Dust)
{
    using namespace LiberaClipSample_detail;
    Trail = shipped<ULiberaSpawnableAsset>(TEXT("FX_SwordTrail"));
    Dust = shipped<ULiberaSpawnableAsset>(TEXT("FX_FootstepDust"));
    Mesh = LoadObject<USkeletalMesh>(nullptr, LB_CHARACTER TEXT("TutorialTPP.TutorialTPP"));
    Swing = shipped<UAnimSequence>(TEXT("AS_Swing"));
    SwingMontage = shipped<UAnimMontage>(TEXT("AM_Swing"));
    WalkMontage = shipped<UAnimMontage>(TEXT("AM_Walk"));
    Ground = shipped<UMaterialInterface>(TEXT("MI_Ground"));
    const auto* range = SwingMontage && SwingMontage->Notifies.Num() == 1 ? Cast<ULiberaTimedEffectNotifyState>(SwingMontage->Notifies[0].NotifyStateClass) : nullptr;
    if (!Trail || !Dust || !Mesh || !Swing || !WalkMontage || !Ground || !range) return false;
    Blade = FTransform(range->Place.Rotation, range->Place.Location);
    return true;
}

void FLiberaClipSample::Place(UWorld& World, USkeletalMeshComponent*& Fighter, USkeletalMeshComponent*& Walker) const
{
    const auto character = [&](double x, UAnimMontage* montage)
    {
        auto* actor = World.SpawnActor<ASkeletalMeshActor>(FVector(x, 0, 0), FRotator::ZeroRotator);
        auto* body = actor->GetSkeletalMeshComponent();
        body->SetSkeletalMesh(Mesh);
        body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        body->SetAnimationMode(EAnimationMode::AnimationSingleNode);
        body->AnimationData.AnimToPlay = montage;
        body->AnimationData.bSavedLooping = body->AnimationData.bSavedPlaying = true;
        body->PlayAnimation(montage, true);
        return body;
    };
    const auto block = [&](const TCHAR* shape, const FTransform& place, AActor* parent, FName socket, UMaterialInterface* material = nullptr)
    {
        auto* actor = World.SpawnActor<AStaticMeshActor>();
        auto* mesh = actor->GetStaticMeshComponent();
        mesh->SetMobility(EComponentMobility::Movable);
        mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, *(FString(TEXT("/Engine/BasicShapes/")) + shape)));
        if (material) mesh->SetMaterial(0, material);
        if (parent)
        {
            actor->AttachToComponent(parent->GetRootComponent(), FAttachmentTransformRules::KeepRelativeTransform, socket);
            actor->SetActorRelativeTransform(place);
        }
        else actor->SetActorTransform(place);
    };
    Fighter = character(150, SwingMontage);
    Walker = character(-150, WalkMontage);
    block(TEXT("Plane.Plane"), FTransform(FQuat::Identity, FVector::ZeroVector, FVector(LiberaClipSample_detail::kLbGroundSide, LiberaClipSample_detail::kLbGroundSide, 1)), nullptr, NAME_None, Ground); // its end stays out of the picture
    // The blade, and the grip in the hand. The cube is 100 cm long.
    block(TEXT("Cube.Cube"), FTransform(Blade.GetRotation(), Blade.GetLocation(), FVector(LiberaClipSample_detail::kLbBladeLength / 100, 0.045, 0.012)),
        Fighter->GetOwner(), TEXT("hand_r"));
    const auto grip = Blade.TransformPosition(FVector(-LiberaClipSample_detail::kLbBladeLength / 2 - 10, 0, 0));
    block(TEXT("Cube.Cube"), FTransform(Blade.GetRotation(), grip, FVector(0.2, 0.03, 0.03)), Fighter->GetOwner(), TEXT("hand_r"));
    const auto light = [&](const FRotator& along, float intensity, bool shadows)
    {
        auto* lamp = World.SpawnActor<ADirectionalLight>(FVector(0, 0, 400), along)->GetLightComponent();
        lamp->SetMobility(EComponentMobility::Movable);
        lamp->SetIntensity(intensity);
        lamp->SetCastShadows(shadows);
        lamp->SetSpecularScale(0); // no glints that jump over the bodies
    };
    light(FRotator(-48, -60, 0), 2.5f, true);
    light(FRotator(-25, -125, 0), 0.8f, false); // the side that the first one leaves black
}

void FLiberaClipSample::PlaceView(UWorld& World) const
{
    const FVector eye(0, 520, 400);
    const auto look = (FVector(0, 0, 95) - eye).Rotation();
    auto* camera = World.SpawnActor<ACameraActor>(eye, look);
    camera->GetCameraComponent()->SetFieldOfView(55);
    // Its setting is private: the first player looks through this camera.
    const auto* player = FindFProperty<FByteProperty>(ACameraActor::StaticClass(), TEXT("AutoActivateForPlayer"));
    if (ensure(player)) player->SetPropertyValue_InContainer(camera, EAutoReceiveInput::Player0);
    World.SpawnActor<APlayerStart>(eye + FVector(0, 300, 0), look); // the player's own body stays out of the picture

    auto* volume = World.SpawnActor<APostProcessVolume>();
    volume->bUnbound = true;
    auto& settings = volume->Settings;
    settings.bOverride_AutoExposureMethod = true;
    settings.AutoExposureMethod = AEM_Manual;
    settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    settings.AutoExposureApplyPhysicalCameraExposure = false;
    settings.bOverride_AutoExposureBias = true;
    settings.AutoExposureBias = 0;
}
