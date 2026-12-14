#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Templates/Function.h"
#include "LiberaRuntimeTypes.h"
#include "LiberaEditorConnectionComponent.generated.h"

class ULiberaEffectComponent;
class ULiberaSpawnableAsset;
struct FLiberaEditorConnectionState;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnLiberaPreviewUpdated,
    ELiberaRuntimeResult, Result, int64, Sequence);

UCLASS(ClassGroup = (Effects), meta = (BlueprintSpawnableComponent, DisplayName = "Libera Editor Connection"))
class LIBERARUNTIMEFORUNREAL_API ULiberaEditorConnectionComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    ULiberaEditorConnectionComponent();
    virtual ~ULiberaEditorConnectionComponent() override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Editor")
    TObjectPtr<ULiberaEffectComponent> Target;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Editor")
    FString Host = TEXT("127.0.0.1");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Editor", meta = (ClampMin = "1", ClampMax = "65535"))
    int32 Port = 8766;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Transient, Category = "Libera Editor", meta = (PasswordField = true))
    FString AccessToken;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Transient, Category = "Libera Editor")
    FString CertificateFingerprint;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Libera Editor")
    bool bAutoConnect = false;

    UPROPERTY(BlueprintReadOnly, Transient, Category = "Libera Editor")
    bool bIsConnected = false;

    UPROPERTY(BlueprintReadOnly, Transient, Category = "Libera Editor")
    bool bEditorPlaying = false;

    UPROPERTY(BlueprintReadOnly, Transient, Category = "Libera Editor")
    int64 LastAppliedSequence = 0;

    UPROPERTY(BlueprintReadOnly, Transient, Category = "Libera Editor")
    ELiberaRuntimeResult LastResult = ELiberaRuntimeResult::NotReady;

    UPROPERTY(BlueprintReadOnly, Transient, Category = "Libera Editor")
    FString Status;

    TFunction<FString(const FString&)> EditorAssetRequestHandler;

    bool QueueEditorMessage(const FString& message);

    UPROPERTY(BlueprintAssignable, Category = "Libera Editor")
    FOnLiberaPreviewUpdated OnPreviewUpdated;

    // Rebind cached value/parameter/signal handles here after a new program is installed.
    UPROPERTY(BlueprintAssignable, Category = "Libera Editor")
    FOnLiberaPreviewUpdated OnPreviewProgramChanged;

    UFUNCTION(BlueprintCallable, Category = "Libera Editor")
    bool ConnectToEditor();

    UFUNCTION(BlueprintCallable, Category = "Libera Editor")
    void DisconnectFromEditor();

    UFUNCTION(BlueprintCallable, Category = "Libera Editor")
    void RequestSnapshot();

    virtual void TickComponent(float deltaTime, ELevelTick tickType, FActorComponentTickFunction* tickFunction) override;
    virtual void BeginDestroy() override;

#if WITH_DEV_AUTOMATION_TESTS
    // Tests drive the package preview without a socket: frames go straight in and TickComponent evaluates them.
    bool BeginPreviewForTest();
    bool ApplyMessageForTest(TConstArrayView<uint8> message) { return ApplyMessage(message); }
    // #179 the previewed effect (index 0) and its preview motion copies.
    int32 PreviewInstanceCountForTest() const;
    ULiberaEffectComponent* PreviewInstanceForTest(int32 index) const;
#endif
    virtual void OnUnregister() override;

protected:
    void BeginSharedPreview();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type endPlayReason) override;

private:
    bool ApplyMessage(TConstArrayView<uint8> message);
    void CloseConnection(bool restoreEffect);
    TSharedPtr<FLiberaEditorConnectionState, ESPMode::NotThreadSafe> State;
    FGuid ViewerId = FGuid::NewGuid();

    UPROPERTY(Transient)
    TObjectPtr<ULiberaSpawnableAsset> PreviewPackage;

    UPROPERTY(Transient)
    TObjectPtr<ULiberaSpawnableAsset> OriginalPackage;
};
