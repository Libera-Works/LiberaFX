#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "LiberaLiveGameSession.h"
#include "LiberaLiveGameEndpointComponent.generated.h"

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
    FLiberaLiveGameSession* GetSession() const { return session.Get(); }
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
    void Publish(const FString& name, const FString& text);
    void Reply(const FString& sequence, liberafx::Result result, const FString& error, const FString& target = {});
    TUniquePtr<FLiberaLiveGameSession> session;
    FString identity, waitingSequence;
    FString debugOwner;
    bool debugOwnerRequired = false;
    liberafx::RequestId waitingRequest{};
    uint64 lastSequence = 0;
    bool hasWaiting = false;
};
