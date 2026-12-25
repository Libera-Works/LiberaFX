#include "Samples/LiberaClipSample.h"

#include "Animation/AnimSequence.h"
#include "Animation/LiberaEffectNotifies.h"
#include "Animation/SkeletalMeshActor.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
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
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LiberaSpawnableAsset.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MovieScene.h"
#include "Samples/LiberaHumanoidTable.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneSkeletalAnimationTrack.h"

namespace LiberaClipSample_detail
{
constexpr auto kLbHalfBlade = 45.0; // cm; the effect is made for a blade of 0.9 m and stands in its middle
constexpr auto kLbGroundSide = 400.0; // m
constexpr auto kLbEdge = 1e-3; // s

template<class T> static T* part(const FString& name)
{
    return LoadObject<T>(nullptr, *FString::Printf(TEXT("%s%s.%s"), FLiberaClipSample::Folder, *name, *name));
}

// The engine's plain materials cannot be used on a skeletal mesh.
static UMaterial* baseMaterial()
{
    static const auto* name = TEXT("M_Figure");
    if (auto* there = FindObject<UMaterial>(nullptr, *FString::Printf(TEXT("%s%s.%s"), FLiberaClipSample::Folder, name, name))) return there;
    auto* material = NewObject<UMaterial>(CreatePackage(*(FString(FLiberaClipSample::Folder) + name)), name, RF_Public | RF_Standalone);
    auto* color = NewObject<UMaterialExpressionVectorParameter>(material);
    color->ParameterName = TEXT("Color");
    auto* roughness = NewObject<UMaterialExpressionScalarParameter>(material);
    roughness->ParameterName = TEXT("Roughness");
    roughness->DefaultValue = 0.7f;
    roughness->MaterialExpressionEditorY = 200;
    for (UMaterialExpression* expression : {static_cast<UMaterialExpression*>(color), static_cast<UMaterialExpression*>(roughness)})
    {
        expression->Material = material;
        expression->MaterialExpressionEditorX = -300;
        material->GetExpressionCollection().AddExpression(expression);
    }
    material->GetEditorOnlyData()->BaseColor.Connect(0, color);
    material->GetEditorOnlyData()->Roughness.Connect(0, roughness);
    material->SetUsageByFlag(MATUSAGE_SkeletalMesh, true);
    material->PostEditChange();
    return material;
}

static UMaterialInterface* makeMaterial(const TCHAR* name, const FLinearColor& color)
{
    auto* material = NewObject<UMaterialInstanceConstant>(CreatePackage(*(FString(FLiberaClipSample::Folder) + name)), name, RF_Public | RF_Standalone);
    material->SetParentEditorOnly(baseMaterial());
    material->SetVectorParameterValueEditorOnly(FName(TEXT("Color")), color);
    material->PostEditChange();
    return material;
}

static FAnimNotifyEvent& addNotify(UAnimSequence& animation, const TCHAR* name, double time)
{
    auto& event = animation.Notifies.AddDefaulted_GetRef();
    event.NotifyName = name;
    event.Link(&animation, static_cast<float>(time));
    event.TriggerTimeOffset = GetTriggerTimeOffsetForType(animation.CalculateOffsetForNotify(event.GetTime()));
    return event;
}

static void addMovements(UMovieScene& scene, const FGuid& figure, const FLiberaHumanoidTable& table)
{
    const auto rate = scene.GetTickResolution();
    auto* track = scene.AddTrack<UMovieSceneSkeletalAnimationTrack>(figure);
    for (auto index = 0; index < table.Shown.Num(); ++index)
    {
        // Where two sections overlap, the one goes over into the other.
        const auto& shown = table.Shown[index];
        auto* animation = FLiberaClipSample::Animation(shown.Clip);
        const auto in = index > 0 ? table.Shown[index - 1].To - shown.From : 0.0;
        const auto out = index + 1 < table.Shown.Num() ? shown.To - table.Shown[index + 1].From : 0.0;
        // A section that repeats its animation sends no notifies in the frame in which it starts again: one section for each round.
        // The last clip plays once, and its last pose stays.
        const auto stays = index + 1 == table.Shown.Num();
        const double length = animation->GetPlayLength();
        for (auto round = 0; round == 0 || (!stays && shown.From + round * length < shown.To - kLbEdge); ++round)
        {
            const auto from = shown.From + round * length;
            const auto start = rate.AsFrameNumber(from);
            auto* section = CastChecked<UMovieSceneSkeletalAnimationSection>(track->AddNewAnimation(start, animation));
            section->SetRange(TRange<FFrameNumber>(start, rate.AsFrameNumber(FMath::Min(from + length, shown.To))));
            if (stays) section->EvalOptions.CompletionMode = EMovieSceneCompletionMode::KeepState;
            auto& weight = section->Params.Weight;
            if (in > 0)
            {
                weight.AddLinearKey(rate.AsFrameNumber(shown.From), 0);
                weight.AddLinearKey(rate.AsFrameNumber(shown.From + in), 1);
            }
            if (out > 0)
            {
                weight.AddLinearKey(rate.AsFrameNumber(shown.To - out), 1);
                weight.AddLinearKey(rate.AsFrameNumber(shown.To), 0);
            }
        }
    }

    auto* moves = scene.AddTrack<UMovieScene3DTransformTrack>(figure);
    auto* way = CastChecked<UMovieScene3DTransformSection>(moves->CreateNewSection());
    way->SetRange(TRange<FFrameNumber>::All());
    moves->AddSection(*way);
    const auto channels = way->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
    for (auto channel = 0; channel < 9; ++channel) channels[channel]->SetDefault(channel < 6 ? 0 : 1);
    for (const auto& [time, along] : table.Way) channels[1]->AddLinearKey(rate.AsFrameNumber(time), along);
}
}

USkeletalMesh* FLiberaClipSample::Mesh() { return LiberaClipSample_detail::part<USkeletalMesh>(TEXT("SK_Humanoid")); }

UAnimSequence* FLiberaClipSample::Animation(const FString& Clip) { return LiberaClipSample_detail::part<UAnimSequence>(TEXT("AS_") + Clip); }

bool FLiberaClipSample::AddEffects(const FLiberaHumanoidTable& Table, ULiberaSpawnableAsset* Trail, ULiberaSpawnableAsset* Dust)
{
    using namespace LiberaClipSample_detail;
    const auto* mesh = Mesh();
    if (!mesh) return false;
    const auto& bones = mesh->GetRefSkeleton();
    const auto tipBone = bones.FindBoneIndex(Table.Tip);
    if (tipBone == INDEX_NONE || bones.GetParentIndex(tipBone) != bones.FindBoneIndex(Table.Hand)) return false;
    const auto tip = bones.GetRefBonePose()[tipBone].GetLocation(); // in the space of the hand's bone
    for (const auto& shown : Table.Shown)
    {
        auto* animation = Animation(shown.Clip);
        if (!animation) return false;
        const auto& events = Table.Clips.FindChecked(shown.Clip);
        animation->Notifies.Reset();
        animation->AnimNotifyTracks.Reset();
        animation->AnimNotifyTracks.Add(FAnimNotifyTrack(TEXT("Effects"), FLinearColor::White));
        for (const auto& [from, to] : events.Trail)
        {
            auto* range = NewObject<ULiberaTimedEffectNotifyState>(animation);
            range->Package = Trail;
            range->Place.Socket = Table.Hand;
            range->Place.Location = tip - tip.GetSafeNormal() * kLbHalfBlade;
            range->Place.Rotation = FRotationMatrix::MakeFromX(tip).Rotator(); // the front of an effect is X
            auto& event = addNotify(*animation, TEXT("Trail of the blade"), from);
            event.NotifyStateClass = range;
            event.SetDuration(static_cast<float>(to - from));
            event.EndLink.Link(animation, static_cast<float>(to));
        }
        for (const auto& landing : events.Landings)
        {
            auto* step = NewObject<ULiberaEffectNotify>(animation);
            step->Package = Dust;
            step->Place.bAttached = false;
            step->Place.Location = landing.Place;
            step->Place.Scale = FVector(landing.Size);
            addNotify(*animation, landing.bLeft ? TEXT("Left foot lands") : TEXT("Right foot lands"), landing.Time).Notify = step;
        }
        animation->RefreshCacheData();
        animation->MarkPackageDirty();
    }
    return true;
}

bool FLiberaClipSample::Place(UWorld& World, const FLiberaHumanoidTable& Table, ULevelSequence& Show)
{
    using namespace LiberaClipSample_detail;
    auto* mesh = Mesh();
    auto* sword = part<UStaticMesh>(TEXT("SM_Sword"));
    if (!mesh || !sword) return false;
    // The colours of the figure's file. The names of the slots are its materials.
    const TPair<FName, UMaterialInterface*> colors[]{
        {TEXT("Shell"), makeMaterial(TEXT("MI_Shell"), FLinearColor(0.8f, 0.74f, 0.62f))},
        {TEXT("Joint"), makeMaterial(TEXT("MI_Joint"), FLinearColor(0.035f, 0.075f, 0.1f))},
        {TEXT("Steel"), makeMaterial(TEXT("MI_Steel"), FLinearColor(0.82f, 0.88f, 0.95f))}};
    const auto paint = [&](auto slots)
    {
        for (auto& slot : slots)
            for (const auto& [name, material] : colors)
                if (slot.MaterialSlotName == name || slot.ImportedMaterialSlotName == name) slot.MaterialInterface = material;
        return slots;
    };
    const auto painted = [](const auto& slots)
    {
        for (const auto& slot : slots)
            if (!slot.MaterialInterface || !slot.MaterialInterface->GetPathName().StartsWith(Folder)) return false;
        return !slots.IsEmpty();
    };
    mesh->SetMaterials(paint(mesh->GetMaterials()));
    sword->SetStaticMaterials(paint(sword->GetStaticMaterials()));
    if (!painted(mesh->GetMaterials()) || !painted(sword->GetStaticMaterials())) return false;
    mesh->PostEditChange();
    sword->PostEditChange();

    auto* figure = World.SpawnActor<ASkeletalMeshActor>(FVector(0, Table.Way[0].Value, 0), FRotator::ZeroRotator);
    figure->SetActorLabel(TEXT("Figure"));
    auto* body = figure->GetSkeletalMeshComponent();
    body->SetSkeletalMesh(mesh);
    body->SetMobility(EComponentMobility::Movable);
    body->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

    // The sword is a part of its own, made in the space of the bone that holds it.
    auto* held = World.SpawnActor<AStaticMeshActor>();
    held->SetActorLabel(TEXT("Sword"));
    held->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    held->GetStaticMeshComponent()->SetStaticMesh(sword);
    held->AttachToComponent(body, FAttachmentTransformRules::KeepRelativeTransform, Table.Hand);

    Show.Initialize();
    auto* scene = Show.GetMovieScene();
    scene->SetDisplayRate(FFrameRate(60, 1));
    scene->SetPlaybackRange(0, scene->GetTickResolution().AsFrameNumber(Table.Length).Value);
    const auto binding = scene->AddPossessable(TEXT("Figure"), ASkeletalMeshActor::StaticClass());
    Show.BindPossessableObject(binding, *figure, &World);
    addMovements(*scene, binding, Table);
    auto* stage = World.SpawnActor<ALevelSequenceActor>();
    stage->SetActorLabel(TEXT("Show"));
    stage->SetSequence(&Show);
    stage->PlaybackSettings.bAutoPlay = true;
    stage->PlaybackSettings.LoopCount.Value = -1; // over and over

    auto* floor = World.SpawnActor<AStaticMeshActor>();
    floor->SetActorLabel(TEXT("Ground"));
    floor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    floor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
    floor->GetStaticMeshComponent()->SetMaterial(0, makeMaterial(TEXT("MI_Ground"), FLinearColor(0.05f, 0.043f, 0.035f))); // dark, so that the dust shows
    floor->SetActorScale3D(FVector(kLbGroundSide, kLbGroundSide, 1)); // its end stays out of the picture

    const auto light = [&](const TCHAR* name, const FVector& along, float intensity, bool shadows)
    {
        auto* sun = World.SpawnActor<ADirectionalLight>(FVector(0, 0, 400), along.Rotation());
        sun->SetActorLabel(name);
        auto* lamp = sun->GetLightComponent();
        lamp->SetMobility(EComponentMobility::Movable);
        lamp->SetIntensity(intensity);
        lamp->SetCastShadows(shadows);
        lamp->SetSpecularScale(0); // no glints that jump over the body
    };
    light(TEXT("Sun"), FVector(-1.0, -0.7, -1.6), 4.5f, true);
    light(TEXT("Fill"), Table.At - Table.Eye, 1.8f, false); // what the camera sees and the first one leaves black

    const auto look = (Table.At - Table.Eye).Rotation();
    auto* camera = World.SpawnActor<ACameraActor>(Table.Eye, look);
    camera->GetCameraComponent()->SetFieldOfView(static_cast<float>(FMath::RadiansToDegrees(2 * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(Table.Fov / 2)) * 16 / 9)))); // level
    // Its setting is private: the first player looks through this camera.
    const auto* player = FindFProperty<FByteProperty>(ACameraActor::StaticClass(), TEXT("AutoActivateForPlayer"));
    if (ensure(player)) player->SetPropertyValue_InContainer(camera, EAutoReceiveInput::Player0);
    World.SpawnActor<APlayerStart>(Table.Eye - look.Vector() * 300, look); // the player's own body stays out of the picture

    auto* volume = World.SpawnActor<APostProcessVolume>();
    volume->bUnbound = true;
    auto& settings = volume->Settings;
    settings.bOverride_AutoExposureMethod = true;
    settings.AutoExposureMethod = AEM_Manual;
    settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    settings.AutoExposureApplyPhysicalCameraExposure = false;
    settings.bOverride_AutoExposureBias = true;
    settings.AutoExposureBias = 0;
    settings.bOverride_MotionBlurAmount = true;
    settings.MotionBlurAmount = 0; // the trail is all there is to see of the fast blade
    return true;
}
