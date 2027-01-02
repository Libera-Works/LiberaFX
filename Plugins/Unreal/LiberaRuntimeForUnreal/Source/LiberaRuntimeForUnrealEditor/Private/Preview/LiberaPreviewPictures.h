#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class ADirectionalLight;
class FPreviewScene;
class UCameraComponent;
class ULiberaEffectComponent;
class ULiberaSpawnableAsset;
class UMaterial;
class USceneCaptureComponent2D;
class UStaticMeshComponent;
class UTextureRenderTarget2D;

/// #400 A sequence of pictures of a package that comes with the request (docs/design/preview-pictures.md): each one before black and
/// before white in linear light, from which the editor takes light and cover. The effect plays in a scene of its own; the preview and its
/// time stay as they are. One request at a time, spread over the editor's frames. Game thread.
class LIBERARUNTIMEFORUNREALEDITOR_API FLiberaPreviewPictures final
{
public:
    /// Sends one text; false while the connection is full.
    using FSend = TFunction<bool(const FString&)>;
    explicit FLiberaPreviewPictures(FSend send);
    ~FLiberaPreviewPictures();
    /// Takes a request of the editor that is about pictures. False: it is about something else.
    bool Take(const FString& request);
    void Tick();
    /// Stops without a result.
    void End();
    bool IsBusy() const { return Stage != EStage::None; }

private:
    enum class EStage { None, Prepare, Warm, Compile, Draw, Finish };
    struct FRequest
    {
        FString Id;
        TArray<int32> Steps;
        FIntPoint Size = FIntPoint::ZeroValue;
        int64 Seed = 1;
        FVector Centre, Forward, Up; // in effect space, metres
        double Width = 0, Height = 0, Depth = 0;
    };
    FString Read(const class FJsonObject& json, FRequest& request, TArray<uint8>& package) const;
    FString MakeScene(const TArray<uint8>& bytes);
    FString StartEffect();
    void EndEffect();
    /// At most a few steps of the effect; true when it has reached this one or has finished.
    bool StepTo(int32 wanted, FString& error);
    bool Shoot(bool white, TArray<FFloat16Color>& pixels);
    FString Queue(int32 index);
    bool SendQueued();
    void Finish(const FString& error);

    FSend Send;
    EStage Stage = EStage::None;
    FRequest Request;
    TArray<uint8> Package;
    TArray<FString> Queued;
    int32 Picture = 0;
    int32 Step = 0;
    double CompileBegan = 0;
    float Scale = 1; // of the picture's numbers, so that light 1 is 1
    TUniquePtr<FPreviewScene> Scene;
    TStrongObjectPtr<UMaterial> White;
    TStrongObjectPtr<ULiberaSpawnableAsset> Asset;
    TStrongObjectPtr<ULiberaEffectComponent> Effect;
    TStrongObjectPtr<UTextureRenderTarget2D> Target;
    TWeakObjectPtr<USceneCaptureComponent2D> Capture;
    TWeakObjectPtr<UCameraComponent> Camera;
    TWeakObjectPtr<UStaticMeshComponent> Wall;
    TWeakObjectPtr<ADirectionalLight> Sun;
};
