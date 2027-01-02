#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/LightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SphereComponent.h"
#include "Components/SplineComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Canvas.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "LiberaFinishTestListener.h"
#include "Gpu/LiberaGpuEffect.h"
#include "LiberaGpuEffectRuntime.h"
#include "LiberaTestGpu.h"
#include "LiberaGpuVerification.h"
#include "LiberaSpawnableAsset.h"
#include "Components/LiberaEffectComponent.h"
#include "ContentStreaming.h"
#include "LiberaEffectPlay.h"
#include "Components/LiberaFieldComponents.h"
#include "Components/LiberaPointSourceComponent.h"
#include "Components/LiberaRenderViewsComponent.h"
#include "LiberaPreparedPoolLibrary.h"
#include "LiberaQualityContext.h"
#include "LiberaQualityLibrary.h"
#include "LiberaScopeTestScene.h"
#include "LiberaSharedEffectWorld.h"
#include "LiberaTestFrame.h"
#include "LiberaTestRenderer.h"
#include "LiberaTestSkip.h"
#include "LiberaTextureAssets.h"
#include "LiberaTestWorld.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionStep.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RHIGlobals.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StaticMeshAttributes.h"
#include "TextureCompiler.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "liberafx/engine/Gpu/LbGpuLayout.generated.h"
#include "liberafx/engine/PointSets/LbGpuPointSetSource.h"

// #602 plays the scenes of the tests that are written once for every engine (docs/design/engine-tests.md) and writes down what it
// read. It judges nothing: Tools/Engine-Tests.py does. -LiberaEngineTestsOutput= has scenes.json from the runner and gets
// unreal.<renderer>/<scene>.json; the effects are below -LiberaEngineTestsFixtures=.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineTests, "Libera.EngineTests",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace LiberaEngineTests
{
// From the axes of the effect (x right, y up, z forward) to Unreal's. The effects play with the axes and the unit that a user has.
FVector Direction(const TArray<TSharedPtr<FJsonValue>> &numbers, int32 first = 0)
{
    return FVector(numbers[first + 2]->AsNumber(), numbers[first]->AsNumber(), numbers[first + 1]->AsNumber());
}

// Metres to centimetres.
FVector Position(const FJsonObject &from, const TCHAR *name) { return Direction(from.GetArrayField(name)) * 100; }

FQuat Turn(double degrees, const TArray<TSharedPtr<FJsonValue>> &about, int32 first = 0)
{
    return FQuat(Direction(about, first).GetSafeNormal(), FMath::DegreesToRadians(degrees));
}

FTransform Place(const FJsonObject &at)
{
    return FTransform(Turn(at.GetNumberField(TEXT("turn")), at.GetArrayField(TEXT("about"))), Position(at, TEXT("position")));
}

TSharedPtr<FJsonValue> Row(std::initializer_list<double> values, bool onlyIds)
{
    TArray<TSharedPtr<FJsonValue>> row;
    for (const auto value : values)
    {
        row.Add(MakeShared<FJsonValueNumber>(value));
        if (onlyIds) break;
    }
    return MakeShared<FJsonValueArray>(row);
}

// Two strips of the ground with a vertex colour each, as an importer stores them: it takes the 8 bits of the file for sRGB.
UStaticMesh *Painted(UObject &owner)
{
    auto *mesh = NewObject<UStaticMesh>(&owner, NAME_None, RF_Transient);
    mesh->AddSourceModel();
    auto &settings = mesh->GetSourceModel(0).BuildSettings;
    settings.bRecomputeNormals = settings.bRecomputeTangents = settings.bGenerateLightmapUVs = false;
    auto *description = mesh->CreateMeshDescription(0);
    auto attributes = FStaticMeshAttributes(*description);
    attributes.Register();
    const auto slot = FName(TEXT("Painted"));
    mesh->GetStaticMaterials().Add(FStaticMaterial(UMaterial::GetDefaultMaterial(MD_Surface), slot, slot));
    const auto group = description->CreatePolygonGroup();
    attributes.GetPolygonGroupMaterialSlotNames()[group] = slot;
    for (const auto &[left, color] : {TPair<float, FColor>{-50.f, FColor(64, 0, 0)}, TPair<float, FColor>{10.f, FColor(128, 64, 191)}})
    {
        TArray<FVertexInstanceID> corners;
        for (const auto &at : {FVector3f(-50, left, 0), FVector3f(-50, left + 40, 0), FVector3f(50, left + 40, 0), FVector3f(50, left, 0)})
        {
            const auto vertex = description->CreateVertex();
            attributes.GetVertexPositions()[vertex] = at;
            const auto corner = corners.Add_GetRef(description->CreateVertexInstance(vertex));
            attributes.GetVertexInstanceNormals()[corner] = FVector3f(0, 0, 1);
            attributes.GetVertexInstanceTangents()[corner] = FVector3f(1, 0, 0);
            attributes.GetVertexInstanceBinormalSigns()[corner] = 1;
            attributes.GetVertexInstanceColors()[corner] = FVector4f(FLinearColor(color));
        }
        description->CreateTriangle(group, {corners[0], corners[1], corners[2]});
        description->CreateTriangle(group, {corners[0], corners[2], corners[3]});
    }
    mesh->CommitMeshDescription(0);
    mesh->Build(true);
    FAssetCompilingManager::Get().FinishAllCompilation();
    return mesh;
}

// What the plugin warns of and its errors, while a scene plays.
struct FWarnings : FOutputDevice
{
    FCriticalSection lock;
    TArray<TSharedPtr<FJsonValue>> told;
    FWarnings() { GLog->AddOutputDevice(this); }
    ~FWarnings() override { GLog->RemoveOutputDevice(this); }
    bool CanBeUsedOnMultipleThreads() const override { return true; }
    void Serialize(const TCHAR *text, ELogVerbosity::Type verbosity, const FName &category) override
    {
        if ((verbosity != ELogVerbosity::Warning && verbosity != ELogVerbosity::Error) || !(category.ToString().Contains(TEXT("Libera")) || FCString::Strstr(text, TEXT("LIBERA FX")))) return;
        FScopeLock scope(&lock);
        told.Add(MakeShared<FJsonValueString>(text));
    }
};

// One scene in a world of its own.
struct FPlayer
{
    const FString &fixtures;
    const FJsonObject &scene;
    FJsonObject &record;
    FString file; // of the record, without .json
    struct FEffect
    {
        const FJsonObject &wanted;
        AActor *actor;
        ULiberaEffectComponent *component;
        FTransform transform;
        bool sees = false; // the depth that the scene asks for
        // What the component of the user plays with; it has the values that only tests read.
        FLiberaEffectPlay *Inner() const { return component->GetPlay(); }
        bool Playing() const { return component->GetState() == ELiberaEffectState::Playing || component->GetState() == ELiberaEffectState::Ending; }
    };
    TArray<FEffect> effects;
    TArray<TStrongObjectPtr<UTexture>> textures;
    TMap<FString, TStrongObjectPtr<ULiberaSpawnableAsset>> packages;
    UWorld *world = nullptr;
    TStrongObjectPtr<ULiberaFinishTestListener> listener; // the step "unload" collects garbage, and a dynamic delegate does not hold who hears
    TMap<FString, USceneComponent *> sources;
    TMap<FString, TPair<ULiberaFieldReceiverComponent *, const TArray<TSharedPtr<FJsonValue>> *>> receivers;
    TMap<FString, USphereComponent *> bodies;
    TMap<int32, UCameraComponent *> cameras;
    LiberaScopeTest::FScopeView studio, beside, later; // for pictures; later: the one that the game shows after the first
    LiberaScopeTest::FScopeView *shown = &studio;
    bool solid = false, broughtProfile = false, streams = false;
    FTransform eye;
    bool seen = false;
    TSharedRef<FJsonObject> reads = MakeShared<FJsonObject>(), frames = MakeShared<FJsonObject>(), answers = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> signals, errors; // errors: of the event

    // What went wrong, or nothing.
    FString Play()
    {
        record.SetObjectField(TEXT("reads"), reads);
        record.SetObjectField(TEXT("frames"), frames);
        record.SetObjectField(TEXT("answers"), answers);
        if (scene.HasField(TEXT("wrong"))) return scene.GetStringField(TEXT("wrong"));
        const auto has = [&](const TCHAR *what)
        {
            return scene.GetArrayField(TEXT("steps")).ContainsByPredicate([&](const TSharedPtr<FJsonValue> &step) { return step->AsObject()->GetStringField(TEXT("what")) == what; });
        };
        if (has(TEXT("prepare"))) CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS); // the scene before has let its effects go: their pools go now
        const auto physics = has(TEXT("body"));
        solid = has(TEXT("box"));
        auto init = UWorld::InitializationValues()
                        .AllowAudioPlayback(false)
                        .CreatePhysicsScene(physics)
                        .RequiresHitProxies(false)
                        .CreateNavigation(false)
                        .CreateAISystem(false)
                        .ShouldSimulatePhysics(physics);
        world = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &init);
        if (!world) return TEXT("no world");
        const auto tier = ULiberaQualityLibrary::GetLiberaQualityTier();
        ON_SCOPE_EXIT
        {
            ULiberaQualityLibrary::SetLiberaQualityTier(tier);
            if (broughtProfile) BringProfile({});
            FLiberaGpuVerification::LoseReadbacks(0);
            if (listener)
                for (const auto &error : listener->Errors) errors.Add(MakeShared<FJsonValueString>(error));
            LiberaTestWorld::Destroy(world);
            if (seen) GEngine->DestroyWorldContext(world);
            for (const auto &texture : textures) texture->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional); // the next scene may miss it
        };
        OpenStudio(*scene.GetObjectField(TEXT("view")));
        if (const auto &second = *scene.GetObjectField(TEXT("beside")); second.GetNumberField(TEXT("metres")) > 0) OpenCamera(beside, second);
        for (const auto &value : scene.GetArrayField(TEXT("effects")))
            if (const auto wrong = Begin(*value->AsObject()); !wrong.IsEmpty()) return wrong;
        for (const auto &value : scene.GetArrayField(TEXT("steps")))
        {
            const auto &step = *value->AsObject();
            const auto what = step.GetStringField(TEXT("what"));
            auto of = 0;
            step.TryGetNumberField(TEXT("of"), of);
            auto &one = effects[of];
            auto *effect = one.component;
            auto result = ELiberaRuntimeResult::Ok;
            if (what == TEXT("step"))
            {
                const auto seconds = static_cast<float>(step.GetNumberField(TEXT("seconds")));
                for (auto frame = step.GetIntegerField(TEXT("frames")); frame > 0; --frame)
                {
                    if (step.HasField(TEXT("move")))
                    {
                        const auto turn = Turn(step.GetNumberField(TEXT("turn")), step.GetArrayField(TEXT("about")));
                        one.transform = FTransform(turn, Position(step, TEXT("move"))) * one.transform;
                        one.actor->SetActorTransform(one.transform);
                    }
                    Advance(seconds);
                    for (auto &item : effects)
                        if (item.wanted.GetBoolField(TEXT("depth")) && !item.sees) item.sees = GiveDepth(*item.actor, item.wanted.GetBoolField(TEXT("orthographic")));
                    if ((beside.View || solid) && step.GetBoolField(TEXT("rendered")))
                    {
                        world->SendAllEndOfFrameUpdates();
                        shown->View->CaptureScene();
                        if (beside.View) beside.View->CaptureScene();
                    }
                    if (streams) IStreamingManager::Get().UpdateResourceStreaming(seconds, true); // all frames of a scene are in one tick of the editor
                    if (step.GetBoolField(TEXT("rendered"))) LiberaTestFrame::EndAndWaitForGpu();
                    for (const auto &item : effects)
                        if (!item.component->LastError.IsEmpty() && item.Playing() && answers->Values.Num() == 0) return TEXT("Advance: ") + item.component->LastError;
                }
            }
            else if (what == TEXT("place"))
            {
                const auto &wanted = step.GetArrayField(TEXT("scale"));
                const auto scale = wanted.IsEmpty() ? one.transform.GetScale3D() : Direction(wanted);
                one.transform = Place(step);
                one.transform.SetScale3D(scale);
                one.actor->SetActorTransform(one.transform);
            }
            else if (what == TEXT("giveMeshes")) BindMeshes(*effect, step.GetArrayField(TEXT("meshes")));
            else if (what == TEXT("reportJump")) effect->ReportOwnerJump(step.GetIntegerField(TEXT("kind")));
            else if (what == TEXT("reportDiscontinuity"))
            {
                const auto &ends = step.GetArrayField(TEXT("ends"));
                effect->ReportOwnerDiscontinuity(Place(*ends[0]->AsObject()), Place(*ends[1]->AsObject()), step.GetIntegerField(TEXT("kind")));
            }
            else if (what == TEXT("newParent"))
            {
                auto *other = NewActor(Place(step));
                one.actor->AttachToActor(other, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
            }
            else if (what == TEXT("carry")) one.actor->GetAttachParentActor()->AttachToActor(NewActor(FTransform::Identity), FAttachmentTransformRules::KeepWorldTransform);
            else if (what == TEXT("body")) AddBody(step);
            else if (what == TEXT("physicsRate")) {} // the physics goes with the pictures
            else if (what == TEXT("box"))
            {
                auto *box = world->SpawnActor<AStaticMeshActor>(Position(step, TEXT("position")), FRotator::ZeroRotator);
                box->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
                box->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
                box->SetActorScale3D(Direction(step.GetArrayField(TEXT("scale"))));
            }
            else if (what == TEXT("hide"))
            {
                const auto how = step.GetStringField(TEXT("how"));
                one.actor->SetActorHiddenInGame(how == TEXT("owner"));
                effect->SetHiddenInGame(how == TEXT("effect"));
            }
            else if (what == TEXT("effectCamera")) effect->EffectCameraOverride = NewCamera(*step.GetObjectField(TEXT("view")));
            else if (what == TEXT("otherCamera"))
            {
                const auto &view = *step.GetObjectField(TEXT("view"));
                if (seen) OpenCamera(later, view);
                if (seen) shown = &later;
                for (auto index = 0; index < effects.Num(); ++index) effects[index].component->EffectCameraOverride = cameras[index] = NewCamera(view);
            }
            else if (what == TEXT("profile")) BringProfile(step.GetStringField(TEXT("source")));
            else if (what == TEXT("takeOut"))
            {
                if (step.GetBoolField(TEXT("on"))) effect->UnregisterComponent();
                else effect->RegisterComponent();
            }
            else if (what == TEXT("losePackage")) effect->Package = nullptr;
            else if (what == TEXT("unload"))
            {
                const ULiberaSpawnableAsset *gone = effect->Package;
                for (auto &other : effects)
                    if (other.component->Package == gone) other.component->Package = nullptr;
                for (auto item = packages.CreateIterator(); item; ++item)
                    if (item.Value().Get() == gone) item.RemoveCurrent();
                CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
            }
            else if (what == TEXT("countPools"))
            {
                auto pools = FLiberaPreparedPoolStatistics{};
                ULiberaPreparedPoolLibrary::GetPreparedPoolStatistics(world, pools);
                result = static_cast<ELiberaRuntimeResult>(pools.Pools);
            }
            else if (what == TEXT("prepare"))
            {
                effect->PreparedHostCapacity = step.GetIntegerField(TEXT("frames"));
                result = effect->Prewarm();
            }
            else if (what == TEXT("setPlace"))
            {
                const auto place = Direction(step.GetArrayField(TEXT("position")));
                const auto name = step.GetStringField(TEXT("name"));
                result = step.GetStringField(TEXT("how")) != TEXT("direction") ? effect->SetPropertyLocation(name, place * 100)
                    : effect->SetPropertySpatial(name, ELiberaSpatialValueKind::Direction, {place.X, place.Y, place.Z});
            }
            else if (what == TEXT("publish")) Publish(step);
            else if (what == TEXT("moveSource")) sources[step.GetStringField(TEXT("source"))]->GetOwner()->SetActorLocation(Position(step, TEXT("position")));
            else if (what == TEXT("removeSource")) sources.FindAndRemoveChecked(step.GetStringField(TEXT("source")))->GetOwner()->Destroy();
            else if (what == TEXT("fieldSource"))
            {
                auto *owner = NewActor(FTransform(Position(step, TEXT("position"))));
                auto *field = NewObject<ULiberaFieldSourceComponent>(owner);
                for (const auto &tag : step.GetArrayField(TEXT("tags"))) field->Tags.Add(tag->AsString());
                field->Radius = step.GetNumberField(TEXT("radius")) * 100;
                field->Strength = step.GetNumberField(TEXT("strength"));
                const auto &channels = step.GetArrayField(TEXT("channels"));
                field->Channels = FVector4(channels[0]->AsNumber(), channels[1]->AsNumber(), channels[2]->AsNumber(), channels[3]->AsNumber());
                field->SetupAttachment(owner->GetRootComponent());
                field->RegisterComponent();
                sources.Add(step.GetStringField(TEXT("source")), field);
            }
            else if (what == TEXT("changeField"))
            {
                auto *field = CastChecked<ULiberaFieldSourceComponent>(sources[step.GetStringField(TEXT("source"))]);
                field->bEnabled = step.GetBoolField(TEXT("on"));
                field->IgnoredEffects.Reset();
                if (const auto index = step.GetIntegerField(TEXT("index")); index >= 0)
                {
                    // As the picker of the Details panel writes it: the actor, and the path of the component in it.
                    auto& ignored = field->IgnoredEffects.AddDefaulted_GetRef();
                    ignored.OtherActor = effects[index].component->GetOwner();
                    ignored.PathToComponent = effects[index].component->GetPathName(effects[index].component->GetOwner());
                }
                const auto kind = step.GetIntegerField(TEXT("kind"));
                if (kind == 1)   // a socket of the mesh that it stands on
                {
                    auto *owner = field->GetOwner();
                    auto *mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
                    auto *palm = NewObject<UStaticMeshSocket>(mesh);
                    palm->SocketName = TEXT("Palm");
                    palm->RelativeLocation = Position(step, TEXT("position")) - owner->GetActorLocation();
                    mesh->AddSocket(palm);
                    auto *body = NewObject<UStaticMeshComponent>(owner);
                    body->SetStaticMesh(mesh);
                    body->SetupAttachment(owner->GetRootComponent());
                    body->RegisterComponent();
                    field->AttachToComponent(body, FAttachmentTransformRules::SnapToTargetNotIncludingScale);
                }
                field->Bones.Reset();
                if (kind != 0) field->Bones.Add(kind == 1 ? TEXT("Palm") : TEXT("NoSuchBone"));
            }
            else if (what == TEXT("receiver"))
            {
                auto *receiver = NewObject<ULiberaFieldReceiverComponent>(NewActor(FTransform::Identity));
                for (const auto &tag : step.GetArrayField(TEXT("tags"))) receiver->Tags.Add(tag->AsString());
                receiver->RegisterComponent();
                receivers.Add(step.GetStringField(TEXT("source")), {receiver, &step.GetArrayField(TEXT("points"))});
            }
            else if (what == TEXT("water"))
            {
                if (const auto wrong = KeepWater(*one.actor, step.GetStringField(TEXT("kind")) == TEXT("Fluid 2D"), file + TEXT(".") + step.GetStringField(TEXT("name")) + TEXT(".water")); !wrong.IsEmpty()) return wrong;
            }
            else if (what == TEXT("picture"))
            {
                if (!TakePicture(studio, step.GetStringField(TEXT("name"))) || (beside.View && !TakePicture(beside, step.GetStringField(TEXT("name")) + TEXT(" beside"))))
                    return TEXT("no picture");
            }
            else if (what == TEXT("look"))
            {
                const auto &view = *step.GetObjectField(TEXT("view"));
                const auto second = step.GetBoolField(TEXT("on"));
                Aim(second ? beside : studio, view);
                if (!second)
                    for (const auto &item : cameras) item.Value->SetWorldLocationAndRotation(eye.GetLocation(), eye.GetRotation());
            }
            else if (what == TEXT("spline")) LaySpline(*one.actor, step.GetArrayField(TEXT("knots")), step.GetBoolField(TEXT("on")));
            else if (what == TEXT("sun")) TurnSun(Direction(step.GetArrayField(TEXT("position"))));
            else if (what == TEXT("camera"))
                for (auto index = 0; index < effects.Num(); ++index) effects[index].component->EffectCameraOverride = step.GetBoolField(TEXT("on")) ? cameras[index] : nullptr;
            else if (what == TEXT("finish")) result = effect->Finish(step.GetNumberField(TEXT("seconds")));
            else if (what == TEXT("stop")) effect->Stop();
            else if (what == TEXT("restart")) result = effect->Restart();
            else if (what == TEXT("pause")) result = effect->SetPaused(step.GetBoolField(TEXT("on")));
            else if (what == TEXT("timeScale")) result = effect->SetTimeScale(step.GetNumberField(TEXT("seconds")));
            else if (what == TEXT("interpolate")) result = effect->SetRenderInterpolation(step.GetBoolField(TEXT("on")));
            else if (what == TEXT("tier")) ULiberaQualityLibrary::SetLiberaQualityTier(step.GetIntegerField(TEXT("tier")));
            else if (what == TEXT("lose")) FLiberaGpuVerification::LoseReadbacks(step.GetIntegerField(TEXT("frames")));
            else if (what == TEXT("play")) result = effect->Play();
            else if (what == TEXT("set")) result = effect->SetPropertyValues(step.GetStringField(TEXT("name")), Numbers(step));
            else if (what == TEXT("clear")) result = step.GetStringField(TEXT("name")).IsEmpty() ? effect->ClearProperties() : effect->ClearProperty(step.GetStringField(TEXT("name")));
            else if (what == TEXT("setInitial")) result = effect->SetInitialPropertyValues(step.GetStringField(TEXT("name")), Numbers(step));
            else if (what == TEXT("clearInitial")) result = effect->ClearInitialProperty(step.GetStringField(TEXT("name")));
            else if (what == TEXT("setInstance"))
            {
                for (const auto &group : one.wanted.GetArrayField(TEXT("instances")))
                    if (group->AsObject()->GetStringField(TEXT("role")) == step.GetStringField(TEXT("role")))
                    {
                        const auto living = Instances(*effect, *group->AsObject());
                        const auto index = step.GetIntegerField(TEXT("index"));
                        if (living.IsEmpty() || index >= living.Num()) return TEXT("no such instance");
                        const auto id = index >= 0 ? living[index].Key : living.Last().Key + 100;
                        result = effect->SetInstanceProperty(living[0].Value, Group(*group->AsObject()), id, step.GetStringField(TEXT("name")), Numbers(step));
                    }
            }
            else if (what == TEXT("signalAt")) result = effect->SendSignalLocation(step.GetStringField(TEXT("name")), Position(step, TEXT("position")));
            else if (what == TEXT("signal")) result = Numbers(step).IsEmpty() ? effect->SendSignal(step.GetStringField(TEXT("name"))) : effect->SendSignalValues(step.GetStringField(TEXT("name")), Numbers(step));
            else if (what == TEXT("untilFinished"))
            {
                auto count = 0;
                for (const auto most = step.GetIntegerField(TEXT("frames")); effect->GetState() != ELiberaEffectState::Finished && count < most; ++count) Advance(1.0f / 60);
                frames->SetNumberField(step.GetStringField(TEXT("name")), count);
            }
            else if (what == TEXT("read"))
            {
                if (const auto wrong = ReadAll(step.GetStringField(TEXT("name")), step.GetBoolField(TEXT("onlyIds"))); !wrong.IsEmpty()) return wrong;
            }
            else return TEXT("This player does not know the step ") + what;
            FString answer;
            step.TryGetStringField(TEXT("answer"), answer);
            if (!answer.IsEmpty()) answers->SetNumberField(answer, static_cast<int32>(result));
            else if (result != ELiberaRuntimeResult::Ok) return what + TEXT(": ") + effect->LastError;
        }
        return {};
    }

    static TArray<double> Numbers(const FJsonObject &step)
    {
        TArray<double> numbers;
        for (const auto &number : step.GetArrayField(TEXT("numbers"))) numbers.Add(number->AsNumber());
        return numbers;
    }

    static FGuid Group(const FJsonObject &group)
    {
        FGuid id;
        FGuid::Parse(group.GetStringField(TEXT("node")), id);
        return id;
    }

    // The living instances of a Spawnable Group: id and generation.
    static TArray<TPair<int64, int64>> Instances(ULiberaEffectComponent &effect, const FJsonObject &group)
    {
        TArray<TPair<int64, int64>> found;
        for (int64 id = 1; id < 65; ++id)
            if (int64 generation = 0; effect.GetInstanceTarget(Group(group), id, generation) == ELiberaRuntimeResult::Ok) found.Emplace(id, generation);
        return found;
    }

    static TArray<TSharedPtr<FJsonValue>> Json(const TArray<double> &numbers)
    {
        TArray<TSharedPtr<FJsonValue>> row;
        for (const auto number : numbers) row.Add(MakeShared<FJsonValueNumber>(number));
        return row;
    }

    // The project has one; an effect cannot bring it.
    void BringProfile(const FString &text)
    {
        FString wrong;
        if (!SetLiberaRuntimeProfileText(text, wrong)) UE_LOG(LogTemp, Warning, TEXT("%s"), *wrong);
        broughtProfile = true;
    }

    void AddBody(const FJsonObject &step)
    {
        auto *actor = world->SpawnActor<AActor>();
        auto *ball = NewObject<USphereComponent>(actor);
        ball->InitSphereRadius(25);
        ball->SetCollisionProfileName(TEXT("PhysicsActor"));
        ball->BodyInstance.SleepFamily = ESleepFamily::Custom;
        ball->BodyInstance.CustomSleepThresholdMultiplier = 0;
        actor->SetRootComponent(ball);
        ball->SetWorldLocation(Position(step, TEXT("position")));
        ball->RegisterComponent();
        ball->SetEnableGravity(false);
        ball->SetLinearDamping(0);
        ball->SetSimulatePhysics(true);
        ball->SetMassOverrideInKg(NAME_None, 5);
        ball->SetCenterOfMass(Position(step, TEXT("scale")));
        bodies.Add(step.GetStringField(TEXT("source")), ball);
        if (step.GetArrayField(TEXT("tags")).IsEmpty()) return;
        auto *receiver = NewObject<ULiberaFieldReceiverComponent>(actor);
        for (const auto &tag : step.GetArrayField(TEXT("tags"))) receiver->Tags.Add(tag->AsString());
        receiver->ForceScale = 0;
        receiver->RegisterComponent();
        receivers.Add(step.GetStringField(TEXT("source")), {receiver, nullptr});
    }

    // A camera of the game that draws nothing.
    UCameraComponent *NewCamera(const FJsonObject &view)
    {
        auto *camera = NewObject<UCameraComponent>(NewActor(FTransform::Identity));
        camera->RegisterComponent();
        const auto place = Look(view);
        camera->SetWorldLocationAndRotation(place.GetLocation(), place.GetRotation());
        return camera;
    }

    AActor *NewActor(const FTransform &at)
    {
        auto *actor = world->SpawnActor<AActor>();
        auto *root = NewObject<USceneComponent>(actor);
        actor->SetRootComponent(root);
        root->RegisterComponent();
        actor->SetActorTransform(at);
        return actor;
    }

    void BindMeshes(ULiberaEffectComponent &effect, const TArray<TSharedPtr<FJsonValue>> &meshes)
    {
        for (const auto &mesh : meshes)
        {
            const auto identity = mesh->AsObject()->GetStringField(TEXT("identity")), shape = mesh->AsObject()->GetStringField(TEXT("shape"));
            if (shape == TEXT("painted"))
            {
                effect.AssetBindings.Add({identity, Painted(effect)});
                continue;
            }
            if (shape == TEXT("bare"))
            {
                auto *bare = DuplicateObject(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")), &effect);
                for (auto &slot : bare->GetStaticMaterials()) slot.MaterialInterface = nullptr;
                effect.AssetBindings.Add({identity, bare});
                continue;
            }
            const auto path = shape == TEXT("plane") ? TEXT("/Engine/BasicShapes/Plane.Plane") : shape == TEXT("cone") ? TEXT("/Engine/BasicShapes/Cone.Cone") : TEXT("/Engine/BasicShapes/Cube.Cube");
            if (identity != path) effect.AssetBindings.Add({identity, LoadObject<UStaticMesh>(nullptr, path)});
        }
    }

    // The first row is on top. An identity that is a path is found like an asset of the project, another one is bound.
    void AddTexture(ULiberaEffectComponent &effect, const FString &identity, int32 width, const TArray<TSharedPtr<FJsonValue>> &numbers, bool mips, bool painted)
    {
        FString package, name;
        if (identity.StartsWith(TEXT("/Engine/"))) return;
        if (!identity.Split(TEXT("."), &package, &name) && identity.StartsWith(TEXT("/Game/")))
        {
            package = identity;
            name = FPaths::GetBaseFilename(identity);
        }
        if (!package.IsEmpty() && FindObject<UTexture>(nullptr, *(package + TEXT(".") + name))) return;
        TArray<FLinearColor> texels;
        texels.SetNum(numbers.Num() / 4);
        const auto height = texels.Num() / width;
        for (auto index = 0; index < texels.Num(); ++index)
            texels[index] = FLinearColor(numbers[index * 4]->AsNumber(), numbers[index * 4 + 1]->AsNumber(), numbers[index * 4 + 2]->AsNumber(), numbers[index * 4 + 3]->AsNumber());
        UTexture2D *texture;
        if (package.IsEmpty())
        {
            texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);
            texture->Source.Init(width, height, 1, 1, TSF_RGBA32F, reinterpret_cast<const uint8 *>(texels.GetData()));
            texture->SRGB = false;
            effect.AssetBindings.Add({identity, texture});
        }
        else
        {
            texture = UTexture2D::CreateTransient(width, height, PF_A32B32G32R32F);
            if (!painted) texture->Rename(*name, CreatePackage(*package), REN_DontCreateRedirectors | REN_NonTransactional);
            auto &mip = texture->GetPlatformData()->Mips[0];
            FMemory::Memcpy(mip.BulkData.Lock(LOCK_READ_WRITE), texels.GetData(), texels.NumBytes());
            mip.BulkData.Unlock();
            if (mips) AddMips(*texture, MoveTemp(texels), width, height);
            texture->UpdateResource();
        }
        textures.Emplace(texture);
        if (!painted) return;
        check(!package.IsEmpty());
        auto *target = NewObject<UTextureRenderTarget2D>(CreatePackage(*package), *name);
        target->RenderTargetFormat = RTF_RGBA16f;
        target->InitAutoFormat(width, height);
        target->UpdateResourceImmediate(true);
        UCanvas *canvas = nullptr;
        auto size = FVector2D::ZeroVector;
        auto context = FDrawToRenderTargetContext{};
        UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(world, target, canvas, size, context);
        canvas->K2_DrawTexture(texture, FVector2D::ZeroVector, size, FVector2D::ZeroVector, FVector2D::UnitVector, FLinearColor::White, BLEND_Opaque);
        UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(world, context);
        textures.Emplace(target);
    }

    // A texture as an import makes it, each texel given 128 x 128 large: the engine has only its small copies loaded. What went wrong, or nothing.
    FString AddStreamed(const FString &identity, int32 width, const TArray<TSharedPtr<FJsonValue>> &numbers)
    {
        constexpr auto times = 128;
        FString package, name;
        if (!identity.Split(TEXT("."), &package, &name)) return TEXT("a streamed texture needs a path: ") + identity;
        const auto wide = width * times, high = numbers.Num() / 4 / width * times;
        TArray<FColor> texels;
        texels.Reserve(wide * high);
        for (auto y = 0; y < high; ++y)
            for (auto x = 0; x < wide; ++x)
            {
                const auto at = (y / times * width + x / times) * 4;
                texels.Add(FLinearColor(numbers[at]->AsNumber(), numbers[at + 1]->AsNumber(), numbers[at + 2]->AsNumber(), numbers[at + 3]->AsNumber()).QuantizeRound());
            }
        auto *texture = NewObject<UTexture2D>(CreatePackage(*package), *name);
        texture->Source.Init(wide, high, 1, 1, TSF_BGRA8, reinterpret_cast<const uint8 *>(texels.GetData()));
        texture->SRGB = false;
        texture->CompressionSettings = TC_VectorDisplacementmap;
        texture->MipGenSettings = TMGS_SimpleAverage;
        texture->UpdateResource();
        FTextureCompilingManager::Get().FinishAllCompilation();
        FlushRenderingCommands();
        textures.Emplace(texture);
        streams = true;
        return texture->IsFullyStreamedIn() ? TEXT("the engine has the whole texture from the start, so the scene asks nothing: is r.TextureStreaming on?") : TEXT("");
    }

    // Each half as large as the one before it, down to one texel: the mean of four, as an import makes them.
    static void AddMips(UTexture2D &texture, TArray<FLinearColor> texels, int32 width, int32 height)
    {
        texture.NeverStream = true;
        while (width > 1 || height > 1)
        {
            const auto wide = FMath::Max(width / 2, 1), high = FMath::Max(height / 2, 1);
            TArray<FLinearColor> half;
            for (auto y = 0; y < high; ++y)
                for (auto x = 0; x < wide; ++x)
                {
                    const auto right = FMath::Min(x * 2 + 1, width - 1), below = FMath::Min(y * 2 + 1, height - 1);
                    half.Add((texels[y * 2 * width + x * 2] + texels[y * 2 * width + right] + texels[below * width + x * 2] + texels[below * width + right]) / 4.f);
                }
            auto *mip = new FTexture2DMipMap(wide, high);
            texture.GetPlatformData()->Mips.Add(mip);
            mip->BulkData.Lock(LOCK_READ_WRITE);
            FMemory::Memcpy(mip->BulkData.Realloc(half.NumBytes()), half.GetData(), half.NumBytes());
            mip->BulkData.Unlock();
            texels = MoveTemp(half);
            width = wide;
            height = high;
        }
    }

    // For a decal: black, with a grey light of its own in the decal's colour.
    // half: only the left half of its picture is there.
    static UMaterial *Glowing(UObject &owner, bool half = false)
    {
        auto *material = NewObject<UMaterial>(&owner, NAME_None, RF_Transient);
        material->MaterialDomain = MD_DeferredDecal;
        material->BlendMode = BLEND_Translucent;
        const auto add = [material](UMaterialExpression *node) { material->GetExpressionCollection().AddExpression(node); };
        // The engine does not export this class.
        auto *color = NewObject<UMaterialExpression>(material, FindObject<UClass>(nullptr, TEXT("/Script/Engine.MaterialExpressionDecalColor")));
        auto *grey = NewObject<UMaterialExpressionConstant>(material), *full = NewObject<UMaterialExpressionConstant>(material);
        grey->R = .1f; // in linear light
        full->R = 1;
        auto *light = NewObject<UMaterialExpressionMultiply>(material);
        light->A.Connect(0, color);
        light->B.Connect(0, grey);
        for (auto *node : TArray<UMaterialExpression *>{color, grey, full, light}) add(node);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, light);
        material->GetEditorOnlyData()->Opacity.Connect(0, full);
        if (half)
        {
            auto *uv = NewObject<UMaterialExpressionTextureCoordinate>(material);
            auto *across = NewObject<UMaterialExpressionComponentMask>(material);
            across->R = 1;
            across->G = across->B = across->A = 0;
            across->Input.Connect(0, uv);
            auto *left = NewObject<UMaterialExpressionStep>(material);
            left->Y.Connect(0, across);
            left->ConstX = .5f;
            for (auto *node : TArray<UMaterialExpression *>{uv, across, left}) add(node);
            material->GetEditorOnlyData()->Opacity.Connect(0, left);
        }
        material->PostEditChange();
        return material;
    }

    // White, and light falls on it.
    static UMaterial *Lit(UObject &owner)
    {
        auto *material = NewObject<UMaterial>(&owner, NAME_None, RF_Transient);
        material->TwoSided = true;
        auto *white = NewObject<UMaterialExpressionConstant>(material), *none = NewObject<UMaterialExpressionConstant>(material);
        white->R = 1;
        none->R = 0;
        for (auto *node : {white, none}) material->GetExpressionCollection().AddExpression(node);
        material->GetEditorOnlyData()->BaseColor.Connect(0, white);
        material->GetEditorOnlyData()->Specular.Connect(0, none);
        material->PostEditChange();
        material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
        return material;
    }

    static UMaterial *Colored(UObject &owner)
    {
        auto *material = NewObject<UMaterial>(&owner, NAME_None, RF_Transient);
        material->SetShadingModel(MSM_Unlit);
        auto *color = NewObject<UMaterialExpressionVectorParameter>(material);
        color->ParameterName = TEXT("Color");
        color->DefaultValue = FLinearColor::White;
        material->GetExpressionCollection().AddExpression(color);
        material->GetEditorOnlyData()->EmissiveColor.Connect(0, color);
        material->PostEditChange();
        material->CheckMaterialUsage(MATUSAGE_InstancedStaticMeshes);
        return material;
    }

    // The spline of this owner, which gets one if it has none.
    static void LaySpline(AActor &actor, const TArray<TSharedPtr<FJsonValue>> &points, bool closed)
    {
        auto *spline = actor.FindComponentByClass<USplineComponent>();
        if (!spline)
        {
            spline = NewObject<USplineComponent>(&actor);
            spline->SetupAttachment(actor.GetRootComponent());
            spline->RegisterComponent();
            actor.AddInstanceComponent(spline);
        }
        spline->ClearSplinePoints(false);
        for (const auto &point : points) spline->AddSplinePoint(Position(*point->AsObject(), TEXT("point")), ESplineCoordinateSpace::Local, false);
        spline->SetClosedLoop(closed, false);
        for (auto index = 0; index < points.Num(); ++index)
        {
            const auto &knot = *points[index]->AsObject(); // Hermite, not Bezier
            spline->SetTangentsAtSplinePoint(index, Position(knot, TEXT("before")) * -3, Position(knot, TEXT("after")) * 3, ESplineCoordinateSpace::Local, false);
        }
        spline->UpdateSpline();
    }

    void Publish(const FJsonObject &step)
    {
        const auto place = Position(step, TEXT("position"));
        auto *owner = NewActor(FTransform(place));
        auto *source = NewObject<ULiberaPointSourceComponent>(owner);
        source->SharedName = step.GetStringField(TEXT("shared"));
        source->SetupAttachment(owner->GetRootComponent());
        owner->AddInstanceComponent(source);
        source->RegisterComponent();
        sources.Add(step.GetStringField(TEXT("source")), source);
        TArray<FVector> points;
        for (const auto &point : step.GetArrayField(TEXT("points"))) points.Add(Position(*point->AsObject(), TEXT("numbers")));
        const auto how = step.GetStringField(TEXT("how"));
        if (how == TEXT("world")) source->SetWorldPoints(points);
        else if (how == TEXT("local"))
            for (const auto &point : points) source->LocalPoints.Add(point - place);
        else
        {
            source->bIncludeChildComponents = true;
            for (const auto &point : points)
            {
                auto *child = NewObject<USceneComponent>(owner);
                child->SetupAttachment(source);
                child->RegisterComponent();
                child->SetWorldLocation(point);
            }
        }
        for (const auto &value : step.GetArrayField(TEXT("attributes")))
        {
            const auto name = value->AsObject()->GetStringField(TEXT("name"));
            TArray<FVector4> rows;
            for (const auto &row : value->AsObject()->GetArrayField(TEXT("rows")))
            {
                const auto &n = row->AsObject()->GetArrayField(TEXT("numbers"));
                if (name == TEXT("Velocity")) rows.Add(FVector4(Direction(n) * 100, 0));
                else if (name == TEXT("Normal")) rows.Add(FVector4(Direction(n), 0));
                else if (name == TEXT("Rotation"))
                {
                    const auto turn = Turn(n[0]->AsNumber(), n, 1);
                    rows.Add(FVector4(turn.X, turn.Y, turn.Z, turn.W));
                }
                else rows.Add(FVector4(n[0]->AsNumber() * (name == TEXT("Radius") ? 100 : 1), 0, 0, 0));
            }
            source->SetPointAttribute(name, rows);
        }
    }

    void Advance(float seconds)
    {
        ++GFrameCounter; // a test is one frame of the engine, and what is looked up once a frame would stay as it is
        if (!bodies.IsEmpty())
        {
            world->SetupPhysicsTickFunctions(seconds);
            world->StartPhysicsSim();
            world->GetPhysicsScene()->WaitPhysScenes(); // the engine waits with a task of its own; the end of a step asserts that it did
            world->FinishPhysicsSim();
        }
        for (const auto &source : sources) source.Value->TickComponent(seconds, LEVELTICK_All, &source.Value->PrimaryComponentTick);
        for (const auto &item : effects)
            if (item.component->IsRegistered()) item.component->TickComponent(seconds, LEVELTICK_All, &item.component->PrimaryComponentTick);
        FWorldDelegates::OnWorldPostActorTick.Broadcast(world, LEVELTICK_All, seconds);
        if (!seen) return;
        LiberaTestFrame::End();
        LiberaScopeTest::WaitForShaders();
    }

    void TurnSun(const FVector &along)
    {
        for (TActorIterator<ADirectionalLight> sun(world); sun; ++sun) sun->SetActorRotation(along.Rotation());
    }

    // An empty black world with a sun straight above, and the camera of the pictures.
    void OpenStudio(const FJsonObject &view)
    {
        const auto metres = view.GetNumberField(TEXT("metres"));
        seen = metres > 0;
        if (!seen) return;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(world);
        studio.Sun(*world);
        OpenCamera(studio, view);
        const auto& shine = view.GetArrayField(TEXT("sun"));
        if (shine.IsEmpty())
            for (TActorIterator<ADirectionalLight> sun(world); sun; ++sun) sun->GetLightComponent()->SetVisibility(false);
        else TurnSun(Direction(shine));
        if (view.GetBoolField(TEXT("shadows")))
            for (TActorIterator<ADirectionalLight> sun(world); sun; ++sun) sun->GetLightComponent()->SetCastShadows(true);
        if (const auto fog = view.GetNumberField(TEXT("fog")); fog > 0)
        {
            auto *air = world->SpawnActor<AExponentialHeightFog>()->GetComponent();
            air->SetFogHeightFalloff(0);
            air->SetFogDensity(fog * 14.427); // powers of 2, for 1000 cm
            air->SetFogInscatteringColor(FLinearColor(.5f, 0, 0));
            studio.View->ShowFlags.SetFog(true);
        }
        if (view.GetBoolField(TEXT("ground")) || view.GetBoolField(TEXT("white")))
            LiberaScopeTest::FScopeView::Ground(*world, LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")), FVector::ZeroVector, 100, view.GetBoolField(TEXT("white")));
    }

    void OpenCamera(LiberaScopeTest::FScopeView &camera, const FJsonObject &view)
    {
        camera.Pixels = view.GetIntegerField(TEXT("size"));
        camera.OpenView(*world, FVector::ZeroVector, FRotator::ZeroRotator);
        camera.View->bAlwaysPersistRenderingState = true; // one view, as those of a game, not a new one for each picture
        camera.View->ProjectionType = ECameraProjectionMode::Orthographic;
        LiberaTestCapture::UngradedColours(*camera.View);
        camera.View->ShowFlags.SetVignette(false); // it darkens the edges of the picture
        if (const auto shows = view.GetStringField(TEXT("shows")); !shows.IsEmpty())
        {
            auto *views = NewObject<ULiberaRenderViewsComponent>(camera.View->GetOwner());
            views->Views.Add(FName(shows));
            views->RegisterComponent();
        }
        Aim(camera, view);
    }

    static FTransform Look(const FJsonObject &view)
    {
        const auto from = Position(view, TEXT("eye"));
        return FTransform(FRotationMatrix::MakeFromXZ(Position(view, TEXT("at")) - from, Direction(view.GetArrayField(TEXT("up")))).ToQuat(), from);
    }

    // The first camera is also the one that the effects know.
    void Aim(LiberaScopeTest::FScopeView &camera, const FJsonObject &view)
    {
        const auto place = Look(view);
        camera.Eye = place.GetLocation();
        camera.View->GetOwner()->SetActorLocationAndRotation(camera.Eye, place.GetRotation());
        camera.View->OrthoWidth = view.GetNumberField(TEXT("metres")) * 100;
        const auto fov = view.GetNumberField(TEXT("fov"));
        camera.View->ProjectionType = fov > 0 ? ECameraProjectionMode::Perspective : ECameraProjectionMode::Orthographic;
        if (fov > 0) camera.View->FOVAngle = fov;
        if (&camera == &studio) eye = place;
    }

    bool TakePicture(LiberaScopeTest::FScopeView &camera, const FString &name)
    {
        TArray<FFloat16Color> pixels;
        LiberaTestFrame::End();
        if (!camera.Take(*world, *(FPaths::GetCleanFilename(file) + TEXT(".") + name), pixels)) return false;
        TArray<uint8> texels;
        texels.Reserve(pixels.Num() * 3);
        for (const auto &pixel : pixels)
        {
            const auto color = FLinearColor(pixel).ToFColor(true);
            texels.Append({color.R, color.G, color.B});
        }
        return FFileHelper::SaveArrayToFile(texels, *(file + TEXT(".") + name + TEXT(".rgb")));
    }

    FString Begin(const FJsonObject &wanted)
    {
        TArray<uint8> bytes;
        if (!FFileHelper::LoadFileToArray(bytes, *FPaths::Combine(fixtures, wanted.GetStringField(TEXT("effect")))))
            return TEXT("no effect ") + wanted.GetStringField(TEXT("effect"));
        if (wanted.GetBoolField(TEXT("manualRoot"))) bytes[28] = 0;
        // Effects of the same file share their asset, as in a game.
        auto &kept = packages.FindOrAdd(wanted.GetStringField(TEXT("effect")) + (bytes[28] ? TEXT("") : TEXT(" manual")));
        if (!kept.IsValid())
        {
            // Mobile shows a texture of an effect only from the file that an import makes, and files need a folder.
            const auto imported = !LiberaTestRenderer::GpuParts();
            kept.Reset(NewObject<ULiberaSpawnableAsset>(imported ? CreatePackage(*(TEXT("/Temp/LiberaEngineTests/") + FGuid::NewGuid().ToString())) : GetTransientPackage()));
            if (kept->SetPackageBytes(bytes) != ELiberaRuntimeResult::Ok) return TEXT("the package is not accepted");
            if (imported)
            {
                LiberaTextureAssets::MakeAgain(*kept);
                FTextureCompilingManager::Get().FinishAllCompilation(); // all frames of a scene are in one tick of the editor, which would finish them later
            }
        }
        auto *package = kept.Get();
        auto transform = Place(wanted);
        transform.SetScale3D(Direction(wanted.GetArrayField(TEXT("scale"))));
        auto *actor = NewActor(transform);
        auto *effect = NewObject<ULiberaEffectComponent>(actor);
        effect->bAutoPlay = false;
        effect->Package = package;
        if (!wanted.GetStringField(TEXT("whenFinished")).IsEmpty()) effect->WhenFinished = ELiberaWhenFinished::Hide;
        effect->RenderView = wanted.GetStringField(TEXT("showsTo"));
        if (const auto profile = wanted.GetStringField(TEXT("profile")); !profile.IsEmpty()) BringProfile(profile);
        if (const auto compute = wanted.GetStringField(TEXT("compute")); !compute.IsEmpty())
        {
            effect->TopologyBackend = compute == TEXT("on") ? ELiberaTopologyBackendChoice::ComputeOnly : ELiberaTopologyBackendChoice::Parent;
            effect->bSkipUnseenDraws = false; // its ribbons are read
        }
        auto *camera = NewObject<UCameraComponent>(actor);
        if (seen)
        {
            camera->SetUsingAbsoluteLocation(true);
            camera->SetUsingAbsoluteRotation(true);
            effect->bSkipUnseenDraws = false;
        }
        camera->RegisterComponent();
        if (seen) camera->SetWorldLocationAndRotation(eye.GetLocation(), eye.GetRotation());
        effect->EffectCameraOverride = camera;
        cameras.Add(effects.Num(), camera);
        if (effects.IsEmpty())
        {
            listener.Reset(NewObject<ULiberaFinishTestListener>(actor));
            listener->OnAnySignal = [this](const FLiberaGameIoEvent &event)
            {
                if (event.InstanceId != 0) return;
                auto row = Json(event.Values);
                row.Insert(MakeShared<FJsonValueString>(event.Name), 0);
                signals.Add(MakeShared<FJsonValueArray>(row));
            };
            effect->OnSignal.AddDynamic(listener.Get(), &ULiberaFinishTestListener::Hear);
        }
        effect->OnError.AddDynamic(listener.Get(), &ULiberaFinishTestListener::HearError);
        for (const auto &texture : wanted.GetArrayField(TEXT("textures")))
            if (texture->AsObject()->GetBoolField(TEXT("streamed")))
            {
                if (const auto wrong = AddStreamed(texture->AsObject()->GetStringField(TEXT("identity")), texture->AsObject()->GetIntegerField(TEXT("width")), texture->AsObject()->GetArrayField(TEXT("texels"))); !wrong.IsEmpty()) return wrong;
            }
            else AddTexture(*effect, texture->AsObject()->GetStringField(TEXT("identity")), texture->AsObject()->GetIntegerField(TEXT("width")), texture->AsObject()->GetArrayField(TEXT("texels")), texture->AsObject()->GetBoolField(TEXT("mips")), texture->AsObject()->GetBoolField(TEXT("painted")));
        BindMeshes(*effect, wanted.GetArrayField(TEXT("meshes")));
        for (const auto &identity : wanted.GetArrayField(TEXT("colored"))) effect->AssetBindings.Add({identity->AsString(), Colored(*effect)});
        for (const auto &identity : wanted.GetArrayField(TEXT("glowing"))) effect->AssetBindings.Add({identity->AsString(), Glowing(*effect)});
        for (const auto &identity : wanted.GetArrayField(TEXT("lit"))) effect->AssetBindings.Add({identity->AsString(), Lit(*effect)});
        for (const auto &identity : wanted.GetArrayField(TEXT("halved"))) effect->AssetBindings.Add({identity->AsString(), Glowing(*effect, true)});
        if (const auto &spline = wanted.GetArrayField(TEXT("spline")); !spline.IsEmpty()) LaySpline(*actor, spline, true);
        effects.Add({wanted, actor, effect, transform});
        actor->AddInstanceComponent(effect);
        effect->RegisterComponent();
        const auto plays = wanted.GetBoolField(TEXT("plays")); // else the step that starts it says what is wrong
        if (effect->Prewarm() != ELiberaRuntimeResult::Ok && plays) return TEXT("Prewarm: ") + effect->LastError;
        if (plays && effect->Play() != ELiberaRuntimeResult::Ok) return TEXT("Play: ") + effect->LastError;
        const auto interpolate = wanted.GetStringField(TEXT("interpolate"));
        if (!interpolate.IsEmpty() && effect->SetRenderInterpolation(interpolate == TEXT("on")) != ELiberaRuntimeResult::Ok) return TEXT("Render Interpolation: ") + effect->LastError;
        return {};
    }

    FString ReadAll(const FString &name, bool onlyIds)
    {
        world->SendAllEndOfFrameUpdates(); // the frame ends: a start gives the GPU its first step with the picture
        TArray<TSharedPtr<FJsonValue>> heard, states;
        for (const auto &signal : listener->Heard) heard.Add(MakeShared<FJsonValueString>(signal));
        auto found = MakeShared<FJsonObject>(), cpu = MakeShared<FJsonObject>(), gpu = MakeShared<FJsonObject>(), births = MakeShared<FJsonObject>();
        found->SetArrayField(TEXT("heard"), heard);
        found->SetObjectField(TEXT("births"), births);
        auto published = MakeShared<FJsonObject>(), instances = MakeShared<FJsonObject>(), topologies = MakeShared<FJsonObject>();
        found->SetObjectField(TEXT("topologies"), topologies);
        auto blended = MakeShared<FJsonObject>(), felt = MakeShared<FJsonObject>();
        found->SetObjectField(TEXT("blended"), blended);
        found->SetObjectField(TEXT("felt"), felt);
        for (const auto &[receiver, asks] : receivers)
        {
            TArray<TSharedPtr<FJsonValue>> rows;
            const auto add = [&](const FLiberaFieldSample &sample)
            {
                rows.Add(Row({static_cast<double>(sample.Count), sample.Influence, sample.Force.Y / 100, sample.Force.Z / 100, sample.Force.X / 100}, false)); // cm/s2
            };
            if (asks.Value)
                for (const auto &ask : *asks.Value) add(asks.Key->QueryAt(Position(*ask->AsObject(), TEXT("numbers"))));
            else // one without places feels now what it feels in a step of the physics
            {
                asks.Key->TickComponent(0, LEVELTICK_All, &asks.Key->PrimaryComponentTick);
                add(asks.Key->LastSample);
            }
            felt->SetArrayField(receiver, rows);
        }
        auto speeds = MakeShared<FJsonObject>();
        found->SetObjectField(TEXT("bodies"), speeds);
        for (const auto &[body, ball] : bodies)
        {
            const auto speed = ball->GetPhysicsLinearVelocity() / 100;
            speeds->SetArrayField(body, Json({speed.Y, speed.Z, speed.X}));
        }
        TArray<liberafx::FieldPhysicsEvent> pushes;
        found->SetNumberField(TEXT("pushes"), LiberaSharedEffects::LastPhysicsEvents(world, pushes));
        found->SetArrayField(TEXT("signals"), signals);
        found->SetObjectField(TEXT("published"), published);
        found->SetObjectField(TEXT("instances"), instances);
        found->SetObjectField(TEXT("cpu"), cpu);
        found->SetObjectField(TEXT("gpu"), gpu);
        reads->SetObjectField(name, found);
        auto shared = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> dangling;
        for (const auto &value : scene.GetArrayField(TEXT("shared")))
        {
            FLiberaSharedPointStats stats;
            ULiberaPointSourceComponent::GetSharedPointStats(world, value->AsString(), stats);
            shared->SetArrayField(value->AsString(), {MakeShared<FJsonValueNumber>(stats.Publishers), MakeShared<FJsonValueNumber>(stats.Points), MakeShared<FJsonValueNumber>(stats.Readers)});
        }
        for (const auto &unknown : ULiberaPointSourceComponent::GetUnpublishedSharedPointNames(world)) dangling.Add(MakeShared<FJsonValueString>(unknown));
        found->SetObjectField(TEXT("shared"), shared);
        found->SetArrayField(TEXT("dangling"), dangling);
        for (const auto &item : effects)
        {
            const auto *inner = item.Inner();
            auto state = MakeShared<FJsonObject>(), values = MakeShared<FJsonObject>(), nodes = MakeShared<FJsonObject>();
            for (const auto &value : item.wanted.GetArrayField(TEXT("nodes")))
            {
                FGuid node;
                FVector4 row;
                auto width = 0;
                const auto role = value->AsObject()->GetStringField(TEXT("role"));
                FGuid::Parse(value->AsObject()->GetStringField(TEXT("node")), node);
                if (item.component->ReadRootValue(node, row, width) != ELiberaRuntimeResult::Ok) return TEXT("Read the node ") + role;
                nodes->SetArrayField(role, {MakeShared<FJsonValueNumber>(row.X), MakeShared<FJsonValueNumber>(row.Y), MakeShared<FJsonValueNumber>(row.Z), MakeShared<FJsonValueNumber>(row.W)});
            }
            for (const auto &value : item.wanted.GetArrayField(TEXT("values")))
            {
                TArray<double> numbers;
                if (item.component->GetPropertyValues(value->AsString(), numbers) != ELiberaRuntimeResult::Ok) numbers.Reset();
                values->SetArrayField(value->AsString(), Json(numbers));
            }
            for (const auto &value : item.wanted.GetArrayField(TEXT("instances")))
            {
                const auto &group = *value->AsObject();
                TArray<TSharedPtr<FJsonValue>> living;
                for (const auto &[id, generation] : Instances(*item.component, group))
                {
                    auto row = MakeShared<FJsonObject>();
                    for (const auto &property : group.GetArrayField(TEXT("values")))
                    {
                        TArray<double> numbers;
                        if (item.component->GetInstanceProperty(generation, Group(group), id, property->AsString(), numbers) != ELiberaRuntimeResult::Ok) numbers.Reset();
                        row->SetArrayField(property->AsString(), Json(numbers));
                    }
                    living.Add(MakeShared<FJsonValueObject>(row));
                }
                instances->SetArrayField(group.GetStringField(TEXT("role")), living);
            }
            int32 logical, primitives, opaque, batches, live, capacity;
            uint64 submitted = 0;
            item.component->GetNativeRenderSubmissionStats(logical, primitives, opaque, batches, live, capacity, submitted);
            FLiberaEffectStatistics statistics;
            item.component->GetStatistics(statistics);
            const auto *counter = statistics.Counters.FindByPredicate([](const auto &one) { return one.Id == TEXT("gpuEventSpawns"); });
            state->SetNumberField(TEXT("particles"), static_cast<double>(statistics.CpuParticles));
            state->SetNumberField(TEXT("unborn"), counter ? static_cast<double>(counter->Value) : -1);
            state->SetNumberField(TEXT("draws"), batches);
            state->SetNumberField(TEXT("drawn"), static_cast<double>(submitted));
            state->SetArrayField(TEXT("fluids"), item.Playing() && item.wanted.GetBoolField(TEXT("fluids")) ? Fluids(*item.actor) : TArray<TSharedPtr<FJsonValue>>{});
            Received(*item.actor, item.Playing() && item.wanted.GetBoolField(TEXT("fluids")), *state);
            TArray<float> vertices;
            int64 computed = 0, onCpu = 0;
            int32 fallback = 0;
            if (inner && item.Playing() && !item.wanted.GetStringField(TEXT("compute")).IsEmpty()) inner->GetTopologyRibbons(vertices, computed, onCpu, fallback);
            state->SetStringField(TEXT("ribbons"), FBase64::Encode(reinterpret_cast<const uint8 *>(vertices.GetData()), vertices.Num() * sizeof(float)));
            state->SetArrayField(TEXT("joined"), {MakeShared<FJsonValueNumber>(static_cast<double>(computed)), MakeShared<FJsonValueNumber>(static_cast<double>(onCpu))});
            state->SetBoolField(TEXT("playing"), item.Playing());
            state->SetStringField(TEXT("error"), item.component->LastError);
            state->SetNumberField(TEXT("time"), inner ? inner->TimeSeconds : 0);
            const auto blend = inner ? inner->ReadRenderBlend() : -1; // below 0: nothing is blended
            state->SetNumberField(TEXT("blend"), blend < 0 ? 1 : blend);
            state->SetNumberField(TEXT("together"), inner ? inner->LastSimulationBatchSize : 0);
            state->SetObjectField(TEXT("values"), values);
            state->SetObjectField(TEXT("nodes"), nodes);
            states.Add(MakeShared<FJsonValueObject>(state));
            if (const auto wrong = Read(item, onlyIds, *cpu, *gpu, *births, *published, *topologies, *blended); !wrong.IsEmpty()) return wrong;
        }
        found->SetArrayField(TEXT("effects"), states);
        return {};
    }

    static TArray<TSharedPtr<FJsonValue>> Fluids(const AActor &actor)
    {
        TArray<TSharedPtr<FJsonValue>> found;
        for (auto *runtime : LiberaTestGpu::Runtimes(&actor))
        {
            auto grids = 0, deliveries = 0;
            auto speed = 0.0f;
            if (!FLiberaGpuVerification::ReadFluidFieldState(*runtime, grids, deliveries, speed)) continue;
            auto fluid = MakeShared<FJsonObject>();
            fluid->SetStringField(TEXT("kind"), runtime->IsFluid3D() ? TEXT("Fluid 3D") : TEXT("Fluid 2D"));
            fluid->SetNumberField(TEXT("grids"), grids);
            fluid->SetNumberField(TEXT("deliveries"), deliveries);
            fluid->SetNumberField(TEXT("speed"), speed);
            fluid->SetNumberField(TEXT("texture"), 0);
            found.Add(MakeShared<FJsonValueObject>(fluid));
        }
        return found;
    }

    // The cells of the only fluid of this kind: the part that is water, then the speed along x and y. 2D: the part is W of the dye; 3D: Z of
    // the second half of the published numbers.
    static FString KeepWater(AActor &actor, bool flat, const FString &path)
    {
        for (auto *runtime : LiberaTestGpu::Runtimes(&actor))
        {
            if (!(flat ? runtime->IsFluid2D() : runtime->IsFluid3D())) continue;
            TArray<FVector4f> motion, dye;
            FIntPoint plane;
            FIntVector grid;
            FString report;
            if (!(flat ? FLiberaGpuVerification::ReadFluid2D(*runtime, motion, dye, plane, report) : FLiberaGpuVerification::ReadFluid3D(*runtime, motion, grid, report))) return TEXT("Read the water: ") + report;
            if (flat) grid = FIntVector(plane.X, plane.Y, 1);
            TArray<uint8> bytes(reinterpret_cast<const uint8 *>(&grid), sizeof(int32) * 3);
            const auto cells = grid.X * grid.Y * grid.Z;
            for (auto cell = 0; cell < cells; ++cell)
            {
                const float row[]{flat ? dye[cell].W : motion[cells + cell].Z, motion[cell].X, motion[cell].Y};
                bytes.Append(reinterpret_cast<const uint8 *>(row), sizeof(row));
            }
            return FFileHelper::SaveArrayToFile(bytes, *path) ? FString() : TEXT("Write ") + path;
        }
        return TEXT("no such fluid");
    }

    // The plane z = 0 of the effect seen from z = 5 against z, in centimetres: view x = Y, y = Z, z = 500 - X; a view of 90 degrees,
    // or one without perspective, 8 m wide, with a step .5 m high in its upper right corner.
    static bool GiveDepth(AActor &actor, bool orthographic)
    {
        constexpr auto size = 64;
        TArray<float> depth;
        depth.Init(500, size * size);
        for (auto texel = 0; orthographic && texel < 16 * 16; ++texel) depth[texel / 16 * size + 48 + texel % 16] = 450;
        const auto projection = orthographic ? -1 / 400.0f : 1.0f;
        const FMatrix worldToView(FPlane(0, 1, 0, 0), FPlane(0, 0, 1, 0), FPlane(-1, 0, 0, 500), FPlane(0, 0, 0, 1));
        const auto runtimes = LiberaTestGpu::Runtimes(&actor);
        return !runtimes.IsEmpty() && FLiberaGpuVerification::SetSceneDepth(*runtimes[0], depth, size, size, worldToView, projection, projection);
    }

    // How often particles and cells came back for World Fields and Particle Fields, and the seconds that each fluid has simulated.
    static void Received(AActor &actor, bool asked, FJsonObject &state)
    {
        TArray<TSharedPtr<FJsonValue>> points, gathers, simulated;
        for (auto *runtime : asked ? LiberaTestGpu::Runtimes(&actor) : TArray<FLiberaGpuEffectRuntime *>())
        {
            if (const auto count = FLiberaGpuVerification::Deliveries(*runtime, liberafx::gpu::GpuSourceKind::Points)) points.Add(MakeShared<FJsonValueNumber>(*count));
            if (const auto count = FLiberaGpuVerification::Deliveries(*runtime, liberafx::gpu::GpuSourceKind::ParticleGrid)) gathers.Add(MakeShared<FJsonValueNumber>(*count));
            if (const auto seconds = FLiberaGpuVerification::ReadFluidTime(*runtime); seconds >= 0) simulated.Add(MakeShared<FJsonValueNumber>(seconds));
        }
        state.SetArrayField(TEXT("points"), points);
        state.SetArrayField(TEXT("gathers"), gathers);
        state.SetArrayField(TEXT("simulated"), simulated);
    }

    static bool Asks(const FJsonObject &wanted, const TCHAR *what, const FString &role)
    {
        return wanted.GetArrayField(what).ContainsByPredicate([&](const TSharedPtr<FJsonValue> &value) { return value->AsString() == role; });
    }

    static FString Read(const FEffect &item, bool onlyIds, FJsonObject &cpu, FJsonObject &gpu, FJsonObject &births, FJsonObject &published, FJsonObject &topologies, FJsonObject &blended)
    {
        const auto playing = item.Playing();
        const auto *effect = item.Inner();
        for (const auto &value : item.wanted.GetArrayField(TEXT("cpu")))
        {
            const auto role = value->AsObject()->GetStringField(TEXT("role"));
            uint32 count = 0;
            if (!playing || !effect)
            {
                cpu.SetArrayField(role, {});
                continue;
            }
            FGuid system;
            FGuid::Parse(value->AsObject()->GetStringField(TEXT("node")), system);
            if (effect->ReadCpuParticleCount(system, count) != ELiberaRuntimeResult::Ok) return TEXT("Count the CPU particles of ") + role;
            TArray<TSharedPtr<FJsonValue>> rows;
            for (uint32 index = 0; index < count; ++index)
            {
                uint64 id = 0;
                double x, y, z, r, g, b, a, sx, sy;
                if (effect->ReadCpuParticleAt(system, index, id, x, y, z, r, g, b, a, sx, sy) != ELiberaRuntimeResult::Ok) return TEXT("Read a CPU particle");
                rows.Add(Row({static_cast<double>(id), x, y, z, r, g, b, a, sx, sy}, onlyIds));
            }
            cpu.SetArrayField(role, rows);
        }
        TSet<FString> publishing;
        for (const auto &role : item.wanted.GetArrayField(TEXT("published")))
        {
            publishing.Add(role->AsString());
            published.SetArrayField(role->AsString(), {});
        }
        const auto runtimes = LiberaTestGpu::Runtimes(item.actor);
        TSet<FLiberaGpuEffectRuntime *> taken;
        for (const auto &value : item.wanted.GetArrayField(TEXT("gpu")))
        {
            const auto &wanted = *value->AsObject();
            const auto capacity = wanted.GetIntegerField(TEXT("capacity"));
            const auto role = wanted.GetStringField(TEXT("role"));
            if (!playing)
            {
                gpu.SetArrayField(role, {});
                continue;
            }
            for (auto *runtime : runtimes)
            {
                if (taken.Contains(runtime)) continue;
                TArray<uint8> state;
                FString report;
                if (!FLiberaGpuVerification::ReadParticles(*runtime, 8192, state, report)) continue; // a fluid
                const auto size = state.Num() / static_cast<int32>(liberafx::gpu::kLbGpuFullParticleBytes);
                if (capacity != 0 && capacity != size) continue;
                taken.Add(runtime);
                if (TArray<uint32> words; FLiberaGpuVerification::ReadSpawnState(*runtime, words, report))
                    births.SetArrayField(role, {MakeShared<FJsonValueNumber>(words[3]), MakeShared<FJsonValueNumber>(words[8]), MakeShared<FJsonValueNumber>(words[5])});
                TArray<TSharedPtr<FJsonValue>> rows;
                for (auto slot = 0; slot < size; ++slot)
                    if (const auto particle = liberafx::gpu::readGpuParticle(state.GetData(), slot); particle.alive)
                        rows.Add(Row({slot + 1.0, particle.position[0], particle.position[1], particle.position[2], particle.color[0], particle.color[1],
                                      particle.color[2], particle.color[3], particle.size[0], particle.size[1], particle.velocity[0],
                                      particle.velocity[1], particle.velocity[2]}, onlyIds));
                gpu.SetArrayField(role, rows);
                if (Asks(item.wanted, TEXT("topologies"), role))
                {
                    TArray<TSharedPtr<FJsonValue>> lines;
                    for (auto topology = 0; topology < FLiberaGpuVerification::TopologyCount(*runtime); ++topology)
                    {
                        TArray<uint32> counters;
                        TArray<FVector4f> points;
                        if (!FLiberaGpuVerification::ReadTopology(*runtime, topology, MAX_int32, counters, points, report)) return TEXT("Read the joined line: ") + report;
                        points.SetNum(FMath::Min(points.Num(), static_cast<int32>(counters[0]) * 3));   // room for more points than there are
                        TArray<TSharedPtr<FJsonValue>> numbers;
                        for (auto index = 0; index < 6; ++index) numbers.Add(MakeShared<FJsonValueNumber>(counters[index]));
                        auto line = MakeShared<FJsonObject>();
                        line->SetArrayField(TEXT("counters"), numbers);
                        line->SetArrayField(TEXT("drawn"), numbers);
                        line->SetStringField(TEXT("points"), FBase64::Encode(reinterpret_cast<const uint8 *>(points.GetData()), points.Num() * sizeof(FVector4f)));
                        lines.Add(MakeShared<FJsonValueObject>(line));
                    }
                    topologies.SetArrayField(role, lines);
                    TArray<uint8> previous, drawn;
                    auto between = false;
                    if (effect && effect->ReadRenderBlend() >= 0 && FLiberaGpuVerification::ReadRenderBlend(*runtime, size, previous, drawn, between, report))
                    {
                        TArray<TSharedPtr<FJsonValue>> places;
                        for (auto slot = 0; slot < size; ++slot)
                            if (const auto particle = liberafx::gpu::readGpuParticle(drawn.GetData(), slot); particle.alive)
                                places.Add(Row({particle.position[0], particle.position[1], particle.position[2]}, false));
                        blended.SetArrayField(role, places);
                    }
                }
                if (publishing.Contains(role))
                {
                    TArray<TSharedPtr<FJsonValue>> items;
                    for (auto index = 0; index < runtime->GetPointSetPublishCount(); ++index)
                        if (const auto wrong = Published(*runtime, index, items); !wrong.IsEmpty()) return TEXT("Read the published points: ") + wrong;
                    published.SetArrayField(role, items);
                }
                break;
            }
            if (!gpu.HasField(role)) return FString::Printf(TEXT("no GPU system of %d particles"), capacity);
        }
        return {};
    }

    // What the system has published, and what Core makes of the same particles.
    static FString Published(FLiberaGpuEffectRuntime &runtime, int32 index, TArray<TSharedPtr<FJsonValue>> &items)
    {
        const auto &from = *runtime.GetPointSetPublish(index);
        const auto joined = from.topology != liberafx::gpu_payload::kLbNoTopologyDraw;
        TArray<uint32> region, segments, counters;
        TArray<uint8> particles;
        TArray<FVector4f> points;
        FString report;
        if (!FLiberaGpuVerification::ReadPointSetPublish(runtime, index, region, particles, points, segments, counters, report)) return report;
        std::vector<std::uint32_t> reference;
        if (!joined) liberafx::gpu_point_set::publishParticles(particles.GetData(), from.slots, from.points, reference, from.events);
        else
            liberafx::gpu_point_set::publishTopology(reinterpret_cast<const liberafx::gpu_point_set::TopologyPoint *>(points.GetData()), counters[0], segments.GetData(), counters[1],
                                                     from.slots, from.points, from.primitives, reference);
        const auto same = region.Num() == static_cast<int32>(reference.size());
        const auto words = same && region[0] == 0 && reference[0] == 0 ? 8 : region.Num();
        auto item = MakeShared<FJsonObject>();
        item->SetNumberField(TEXT("events"), from.events);
        item->SetBoolField(TEXT("joined"), joined);
        item->SetNumberField(TEXT("primitives"), from.primitives);
        item->SetNumberField(TEXT("points"), from.points);
        const auto counts = FLiberaGpuVerification::PointSetCounts(runtime, index);
        item->SetNumberField(TEXT("queued"), counts.deliveries + counts.pending);
        item->SetNumberField(TEXT("handedOver"), counts.deliveries);
        item->SetStringField(TEXT("region"), FBase64::Encode(reinterpret_cast<const uint8 *>(region.GetData()), words * 4));
        item->SetStringField(TEXT("reference"), FBase64::Encode(reinterpret_cast<const uint8 *>(reference.data()), (same ? words : static_cast<int32>(reference.size())) * 4));
        items.Add(MakeShared<FJsonValueObject>(item));
        return {};
    }
};
} // namespace LiberaEngineTests

bool FLiberaEngineTests::RunTest(const FString &)
{
    FString fixtures, output, text, renderer = TEXT("deferred");
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineTestsFixtures="), fixtures) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaEngineTestsOutput="), output))
        return LiberaTestSkip::MissingArgument(*this, TEXT("LiberaEngineTestsFixtures"));
    FParse::Value(FCommandLine::Get(), TEXT("LiberaRenderer="), renderer);
    if (GUsingNullRHI)
    {
        AddError(TEXT("A real GPU is required."));
        return false;
    }
    TSharedPtr<FJsonObject> list;
    if (!TestTrue(TEXT("Read the scenes"), FFileHelper::LoadFileToString(text, *FPaths::Combine(output, TEXT("scenes.json"))) &&
                  FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), list)))
        return false;
    for (const auto &value : list->GetArrayField(TEXT("scenes")))
    {
        const auto &scene = *value->AsObject();
        if (FString only; scene.TryGetStringField(TEXT("only"), only) && !only.IsEmpty() && only != TEXT("unreal")) continue;
        auto record = MakeShared<FJsonObject>();
        const auto file = FPaths::Combine(output, TEXT("unreal.") + renderer, scene.GetStringField(TEXT("name")));
        LiberaEngineTests::FPlayer player{fixtures, scene, *record, file};
        {
            LiberaEngineTests::FWarnings warnings;
            record->SetStringField(TEXT("error"), player.Play());
            record->SetArrayField(TEXT("errors"), player.errors);
            GLog->Flush();
            record->SetArrayField(TEXT("told"), warnings.told);
        }
        FString written;
        FJsonSerializer::Serialize(record, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&written));
        TestTrue(TEXT("Write ") + file, FFileHelper::SaveStringToFile(written, *(file + TEXT(".json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
    }
    return true;
}
#endif
