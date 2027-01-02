#include "LiberaPreviewPictures.h"
#include "LiberaEditorPreviewSessionDetail.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Gpu/LiberaGpuEffectRuntime.h"
#include "LiberaSpawnableAsset.h"
#include "Misc/Base64.h"
#include "Misc/Compression.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "TextureResource.h"

namespace LiberaPreviewPicturesDetail
{
// One message carries at most this many bytes of pixels before compression; with base64 it stays below 1 MiB.
constexpr int32 kLbMaximumPart = 640 * 1024;
constexpr int32 kLbMaximumPackage = 16 * 1024 * 1024;
constexpr int32 kLbMaximumStep = 4200;
constexpr int32 kLbStepsPerFrame = 4;
constexpr float kLbStep = 1.0f / 60;
constexpr double kLbCompileSeconds = 60; // the editor waits 90 s for a message
const TCHAR* const kLbInvalid = TEXT("Invalid picture sequence request.");

bool ReadThree(const FJsonObject& json, const TCHAR* name, FVector& out)
{
    const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
    if (!json.TryGetArrayField(name, values) || values->Num() != 3) return false;
    for (auto axis = 0; axis < 3; ++axis)
        if (!(*values)[axis]->TryGetNumber(out[axis]) || !FMath::IsFinite(out[axis])) return false;
    return true;
}

// Effect space (X right, Y up, Z forward) in Unreal's axes (X forward, Y right, Z up).
FVector Host(const FVector& value) { return FVector(value.Z, value.X, value.Y); }

// zlib, as base64.
bool Pack(const uint8* bytes, int32 count, FString& out)
{
    auto size = FCompression::CompressMemoryBound(NAME_Zlib, count);
    auto packed = TArray<uint8>{};
    packed.SetNumUninitialized(size);
    if (!FCompression::CompressMemory(NAME_Zlib, packed.GetData(), size, bytes, count, COMPRESS_BiasSpeed)) return false;
    out = FBase64::Encode(packed.GetData(), size);
    return true;
}

FString Result(const FString& id, int32 pictures, const FString& error)
{
    return FString::Printf(
        TEXT("{\"type\":\"preview_pictures_result\",\"requestId\":\"%s\",\"operation\":\"pictureSequence\",\"pictures\":%d,\"error\":%s}"), *id, pictures,
        error.IsEmpty() ? TEXT("null") : *(TEXT("\"") + error.ReplaceCharWithEscapedChar() + TEXT("\"")));
}
}
using namespace LiberaPreviewPicturesDetail;

FLiberaPreviewPictures::FLiberaPreviewPictures(FSend send) : Send(MoveTemp(send)) {}
FLiberaPreviewPictures::~FLiberaPreviewPictures() { End(); }

bool FLiberaPreviewPictures::Take(const FString& request)
{
    check(IsInGameThread());
    // The package makes this text long, and most requests are others.
    if (!request.Contains(TEXT("\"preview_pictures"), ESearchCase::CaseSensitive)) return false;
    auto json = TSharedPtr<FJsonObject>{};
    auto type = FString{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(request), json) || !json || !json->TryGetStringField(TEXT("type"), type)) return false;
    if (type != TEXT("preview_pictures") && type != TEXT("preview_pictures_cancel")) return false;
    auto read = FRequest{};
    auto id = FGuid{};
    // The id goes back inside a text: only an id.
    if (!json->TryGetStringField(TEXT("requestId"), read.Id) || !FGuid::ParseExact(read.Id, EGuidFormats::DigitsWithHyphens, id)) return true;
    if (type == TEXT("preview_pictures_cancel"))
    {
        if (read.Id == Request.Id) End();
        return true;
    }
    auto package = TArray<uint8>{};
    const auto error = IsBusy() ? FString(TEXT("The engine is still drawing the pictures of an earlier request.")) : Read(*json, read, package);
    if (!error.IsEmpty())
    {
        Send(Result(read.Id, 0, error));
        return true;
    }
    Request = MoveTemp(read);
    Package = MoveTemp(package);
    Picture = 0;
    Stage = EStage::Prepare;
    return true;
}

FString FLiberaPreviewPictures::Read(const FJsonObject& json, FRequest& request, TArray<uint8>& package) const
{
    auto format = FString{}, text = FString{};
    auto bytes = int32{};
    const TSharedPtr<FJsonObject>* view = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* steps = nullptr;
    json.TryGetNumberField(TEXT("seed"), request.Seed);
    if (!json.TryGetStringField(TEXT("format"), format) || format != TEXT("rgb16f") || !json.TryGetStringField(TEXT("package"), text) ||
        !json.TryGetNumberField(TEXT("packageBytes"), bytes) || bytes < 1 || bytes > kLbMaximumPackage ||
        !json.TryGetNumberField(TEXT("width"), request.Size.X) || !json.TryGetNumberField(TEXT("height"), request.Size.Y) ||
        request.Size.GetMin() < 16 || request.Size.GetMax() > 2048 || !json.TryGetArrayField(TEXT("steps"), steps) || steps->IsEmpty() ||
        !json.TryGetObjectField(TEXT("view"), view) || !ReadThree(**view, TEXT("center"), request.Centre) ||
        !ReadThree(**view, TEXT("forward"), request.Forward) || !ReadThree(**view, TEXT("up"), request.Up) ||
        !(*view)->TryGetNumberField(TEXT("width"), request.Width) || !(*view)->TryGetNumberField(TEXT("height"), request.Height) ||
        !(*view)->TryGetNumberField(TEXT("depth"), request.Depth) || !(request.Width > 0) || !(request.Height > 0) || !(request.Depth >= 0))
        return kLbInvalid;
    for (const auto& value : *steps)
    {
        auto step = int32{};
        if (!value->TryGetNumber(step) || step < 0 || step > kLbMaximumStep || (!request.Steps.IsEmpty() && step <= request.Steps.Last())) return kLbInvalid;
        request.Steps.Add(step);
    }
    if (GUsingNullRHI) return TEXT("Unreal runs without a renderer (-nullrhi).");
    auto packed = TArray<uint8>{};
    package.SetNumUninitialized(bytes);
    if (!FBase64::Decode(text, packed) || packed.IsEmpty() ||
        !FCompression::UncompressMemory(NAME_Zlib, package.GetData(), package.Num(), packed.GetData(), packed.Num())) return kLbInvalid;
    return {};
}

FString FLiberaPreviewPictures::MakeScene(const TArray<uint8>& bytes)
{
    Asset.Reset(NewObject<ULiberaSpawnableAsset>(GetTransientPackage(), NAME_None, RF_Transient));
    if (Asset->SetPackageBytes(bytes) != ELiberaRuntimeResult::Ok) return TEXT("Unreal could not read the package.");
    auto construction = FPreviewScene::ConstructionValues{};
    construction.SetTransactional(false).SetCreatePhysicsScene(false).AllowAudioPlayback(false).SetCreateDefaultLighting(false);
    Scene = MakeUnique<FPreviewScene>(construction);
    auto* world = Scene->GetWorld();
    auto transient = FActorSpawnParameters{};
    transient.ObjectFlags = RF_Transient;
    world->SpawnActor<ALiberaPostProcessController>(transient); // without one an effect does not change the screen (#526)
    auto* sun = world->SpawnActor<ADirectionalLight>(transient);
    auto* shines = CastChecked<UDirectionalLightComponent>(sun->GetLightComponent());
    shines->SetMobility(EComponentMobility::Movable);
    shines->SetIntensity(UE_PI); // a white matte surface that faces it shows 1
    sun->SetActorRotation(Host(FVector(.3214, -.7660, .5567)).Rotation()); // as in the other engines
    Sun = sun;

    constexpr auto units = 100.0;
    const auto centre = Host(Request.Centre) * units;
    const auto forward = Host(Request.Forward).GetSafeNormal();
    const auto rotation = FRotationMatrix::MakeFromXZ(forward, Host(Request.Up)).ToQuat();
    // As far in front of the box as it is deep.
    const auto away = FMath::Max(Request.Depth * 1.5, .1) * units;
    auto* seen = world->SpawnActor<ASceneCapture2D>(transient);
    seen->SetActorLocationAndRotation(centre - forward * away, rotation);
    auto* capture = seen->GetCaptureComponent2D();
    Target.Reset(NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient));
    Target->ClearColor = FLinearColor::Black;
    Target->InitCustomFormat(Request.Size.X, Request.Size.Y, PF_FloatRGBA, true);
    Target->UpdateResourceImmediate();
    capture->TextureTarget = Target.Get();
    capture->bCaptureEveryFrame = false;
    capture->bCaptureOnMovement = false;
    capture->bAlwaysPersistRenderingState = true;
    capture->ProjectionType = ECameraProjectionMode::Orthographic;
    capture->OrthoWidth = Request.Width * units;
    // The passes of ours run with the post-process chain, so the picture is taken at its end, without what the chain adds.
    capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorHDR;
    auto& flags = capture->ShowFlags;
    flags.SetTemporalAA(false);
    flags.SetAntiAliasing(false);
    flags.SetMotionBlur(false);
    flags.SetBloom(false);
    flags.SetFog(false);
    flags.SetAtmosphere(false);
    flags.SetLensFlares(false);
    flags.SetGrain(false);
    flags.SetLocalExposure(false);
    capture->PostProcessBlendWeight = 1;
    auto& post = capture->PostProcessSettings;
    post.bOverride_VignetteIntensity = true;
    post.VignetteIntensity = 0;
    post.bOverride_ToneCurveAmount = true;
    post.ToneCurveAmount = 0;
    post.bOverride_ExpandGamut = true;
    post.ExpandGamut = 0;
    post.bOverride_BlueCorrection = true;
    post.BlueCorrection = 0;
    post.bOverride_AutoExposureMethod = true;
    post.AutoExposureMethod = AEM_Manual;
    post.bOverride_AutoExposureBias = true;
    post.AutoExposureBias = 0;
    post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
    post.AutoExposureApplyPhysicalCameraExposure = false;
    Capture = capture;

    auto* actor = world->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, transient);
    auto* root = NewObject<USceneComponent>(actor, NAME_None, RF_Transient);
    actor->SetRootComponent(root);
    root->RegisterComponent();
    auto* camera = NewObject<UCameraComponent>(actor, NAME_None, RF_Transient);
#if WITH_EDITORONLY_DATA
    camera->SetCameraMesh(nullptr);
    camera->bDrawFrustumAllowed = false;
#endif
    camera->SetupAttachment(root);
    camera->SetProjectionMode(ECameraProjectionMode::Orthographic);
    camera->SetOrthoWidth(Request.Width * units);
    camera->SetAspectRatio(static_cast<float>(Request.Size.X) / Request.Size.Y);
    camera->RegisterComponent();
    camera->SetWorldLocationAndRotation(centre - forward * away, rotation);
    Camera = camera;
    // White light behind the box: a wall that fills the picture.
    White.Reset(CreatePreviewColorMaterial());
    auto* wall = NewObject<UStaticMeshComponent>(actor, NAME_None, RF_Transient);
    wall->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    wall->SetMaterial(0, White.Get());
    wall->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    wall->SetCastShadow(false);
    wall->SetupAttachment(root);
    wall->RegisterComponent();
    wall->SetWorldTransform(FTransform(rotation, centre + forward * away, FVector(.01, Request.Width * 1.5, Request.Height * 1.5)));
    wall->SetVisibility(false);
    Wall = wall;
    return StartEffect();
}

FString FLiberaPreviewPictures::StartEffect()
{
    EndEffect();
    Step = 0;
    auto* actor = Camera->GetOwner();
    Effect.Reset(NewObject<ULiberaEffectComponent>(actor, NAME_None, RF_Transient));
    Effect->bAutoPlay = false;
    Effect->RegisterComponent();
    Effect->HostUnitsPerMetre = 100;
    Effect->AssetBindings.Add({TEXT("builtin:unlit-color"), White.Get()});
    Effect->EffectCameraOverride = Camera.Get();
    Effect->SceneLight = Sun.Get();
    Effect->bFollowsEditor = true; // only the steps below move it
    Effect->SetSeed(Request.Seed);
    auto result = Effect->SetPackage(Asset.Get());
    if (result == ELiberaRuntimeResult::Ok) result = Effect->Play();
    if (result == ELiberaRuntimeResult::Ok && Effect->GetState() != ELiberaEffectState::Loading) return {};
    return TEXT("Unreal could not play the effect: ") + Effect->LastError;
}

void FLiberaPreviewPictures::EndEffect()
{
    if (!Effect.IsValid()) return;
    Effect->Stop();
    Effect->DestroyComponent();
    Effect.Reset();
}

bool FLiberaPreviewPictures::StepTo(int32 wanted, FString& error)
{
    for (auto count = 0; Step < wanted && Effect->GetState() != ELiberaEffectState::Finished; ++count)
    {
        if (count == kLbStepsPerFrame) return false;
        const auto before = Effect->GetSteppedSeconds();
        FLiberaGpuEffectRuntime::BeginStepApart();
        Effect->TickComponent(kLbStep, LEVELTICK_All, nullptr); // no tick function: a step, not a frame of the engine
        FLiberaGpuEffectRuntime::EndStepApart();
        if (Effect->LastResult != ELiberaRuntimeResult::Ok)
        {
            error = FString::Printf(TEXT("Unreal could not play the effect at %.3f s: %s"), Step * kLbStep, *Effect->LastError);
            return true;
        }
        if (Effect->GetState() != ELiberaEffectState::Finished && Effect->GetSteppedSeconds() <= before) return false; // it waits for something
        ++Step;
    }
    return true;
}

bool FLiberaPreviewPictures::Shoot(bool white, TArray<FFloat16Color>& pixels)
{
    Wall->SetVisibility(white);
    Scene->GetWorld()->SendAllEndOfFrameUpdates();
    Capture->CaptureScene();
    auto* resource = Target->GameThread_GetRenderTargetResource();
    return resource && resource->ReadFloat16Pixels(pixels) && pixels.Num() == Request.Size.X * Request.Size.Y;
}

FString FLiberaPreviewPictures::Queue(int32 index)
{
    TArray<uint8> shades[2];
    for (auto shade = 0; shade < 2; ++shade)
    {
        auto pixels = TArray<FFloat16Color>{};
        if (!Shoot(shade == 1, pixels)) return TEXT("Unreal gave no picture.");
        shades[shade].SetNumUninitialized(pixels.Num() * 6);
        auto* to = reinterpret_cast<FFloat16*>(shades[shade].GetData());
        for (const auto& pixel : pixels)
        {
            *to++ = pixel.R.GetFloat() * Scale;
            *to++ = pixel.G.GetFloat() * Scale;
            *to++ = pixel.B.GetFloat() * Scale;
        }
    }
    const auto stride = Request.Size.X * 6;
    const auto most = FMath::Max(1, kLbMaximumPart / (stride * 2));
    for (auto row = 0; row < Request.Size.Y; row += most)
    {
        const auto rows = FMath::Min(most, Request.Size.Y - row);
        FString packed[2];
        for (auto shade = 0; shade < 2; ++shade)
            if (!Pack(shades[shade].GetData() + row * stride, rows * stride, packed[shade])) return TEXT("Unreal could not pack a picture.");
        Queued.Add(FString::Printf(
            TEXT("{\"type\":\"preview_pictures_part\",\"requestId\":\"%s\",\"operation\":\"pictureSequence\",\"index\":%d,\"row\":%d,\"rows\":%d,\"black\":\""),
            *Request.Id, index, row, rows) + packed[0] + TEXT("\",\"white\":\"") + packed[1] + TEXT("\"}"));
    }
    return {};
}

// What does not fit into the connection now goes in a later frame.
bool FLiberaPreviewPictures::SendQueued()
{
    auto sent = 0;
    while (sent < Queued.Num() && Send(Queued[sent])) ++sent;
    Queued.RemoveAt(0, sent);
    return Queued.IsEmpty();
}

void FLiberaPreviewPictures::Tick()
{
    if (Stage == EStage::None || !SendQueued()) return;
    auto error = FString{};
    auto pixels = TArray<FFloat16Color>{};
    switch (Stage)
    {
    case EStage::Prepare:
        error = MakeScene(Package);
        Package.Empty();
        Stage = EStage::Warm;
        break;
    case EStage::Warm: // a first pass makes what is made on first use and asks for every shader
        if (!StepTo(FMath::Min(Request.Steps[0], 2), error) || !error.IsEmpty()) break;
        for (const auto white : {false, true}) Shoot(white, pixels);
        CompileBegan = FPlatformTime::Seconds();
        Stage = EStage::Compile;
        break;
    case EStage::Compile:
        if (GShaderCompilingManager && GShaderCompilingManager->IsCompiling() && FPlatformTime::Seconds() - CompileBegan < kLbCompileSeconds) break;
        for (const auto white : {false, true}) Shoot(white, pixels);
        EndEffect();
        // The wall alone: what its light of 1 is in the picture.
        if (!Shoot(true, pixels) || !(pixels[pixels.Num() / 2].G.GetFloat() > .01f))
        {
            error = TEXT("Unreal gave no picture.");
            break;
        }
        Scale = 1 / pixels[pixels.Num() / 2].G.GetFloat();
        error = StartEffect();
        Stage = EStage::Draw;
        break;
    case EStage::Draw:
        if (!StepTo(Request.Steps[Picture], error) || !error.IsEmpty()) break;
        error = Queue(Picture);
        if (error.IsEmpty() && ++Picture == Request.Steps.Num()) Finish({});
        else SendQueued();
        break;
    default: // the result has gone
        End();
        return;
    }
    if (!error.IsEmpty()) Finish(error);
}

// The result goes as the pictures do, after them.
void FLiberaPreviewPictures::Finish(const FString& error)
{
    if (!error.IsEmpty()) Queued.Empty();
    Queued.Add(Result(Request.Id, Picture, error));
    Stage = EStage::Finish;
}

void FLiberaPreviewPictures::End()
{
    if (Stage == EStage::None) return;
    Stage = EStage::None;
    EndEffect();
    Request = {};
    Package.Empty();
    Queued.Empty();
    Capture.Reset();
    Scene.Reset();
    Target.Reset();
    Asset.Reset();
    White.Reset();
}
