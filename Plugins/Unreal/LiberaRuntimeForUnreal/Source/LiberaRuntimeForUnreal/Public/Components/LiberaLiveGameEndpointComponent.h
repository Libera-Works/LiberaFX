#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LiberaSpawnableComponent.h"
#include "LiberaLiveGameEndpointComponent.generated.h"

class FLiberaLiveGameSession;
struct ILiberaLiveGame;

// Its work is in the module LiberaLivePreview, which Shipping builds do not contain: there it does nothing, and says so.
// Separate explicitly isolated, local-only development transport. Not preview
// TLS, no listener/remote discovery/credentials; provision a private spool root.
UCLASS(ClassGroup = (Effects), meta = (BlueprintSpawnableComponent))
class LIBERARUNTIMEFORUNREAL_API ULiberaLiveGameEndpointComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    ULiberaLiveGameEndpointComponent();
    virtual ~ULiberaLiveGameEndpointComponent() override;
    UPROPERTY(EditAnywhere, Category = "Libera Live Development")
    bool bDevelopmentOptIn = false;
    UPROPERTY(EditAnywhere, Category = "Libera Live Development")
    FString IsolatedSessionRoot;
    UPROPERTY(EditAnywhere, Category = "Libera Live Development")
    TArray<FLiberaSpawnableAssetBinding> AssetBindings;
    UPROPERTY(VisibleAnywhere, Category = "Libera Live Development")
    FString EndpointDirectory;
    UPROPERTY(VisibleAnywhere, Category = "Libera Live Development")
    FString LastError;
    FLiberaLiveGameSession* GetSession() const; // LiberaLiveGameSession.h of LiberaLivePreview; null while it does not run
    // Test/explicit host entry points; all game-thread only.
    bool StartEndpoint();
    void PumpEndpoint();
    void StopEndpoint();
    virtual void TickComponent(float deltaTime, ELevelTick tickType, FActorComponentTickFunction* tickFunction) override;
protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type reason) override;
    virtual void OnComponentDestroyed(bool destroyingHierarchy) override;
private:
    TSharedPtr<ILiberaLiveGame, ESPMode::NotThreadSafe> LiveGame;
};
