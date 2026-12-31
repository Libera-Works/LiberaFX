// The endpoint in a level or Blueprint. What it does is in the module LiberaLivePreview (LiberaLiveGameSession.cpp).
#include "LiberaLiveGameEndpointComponent.h"
#include "LiberaLivePreviewParts.h"

ULiberaLiveGameEndpointComponent::ULiberaLiveGameEndpointComponent() { PrimaryComponentTick.bCanEverTick = true; }
ULiberaLiveGameEndpointComponent::~ULiberaLiveGameEndpointComponent() = default;

void ULiberaLiveGameEndpointComponent::BeginPlay()
{
    Super::BeginPlay();
    StartEndpoint();
}

void ULiberaLiveGameEndpointComponent::EndPlay(const EEndPlayReason::Type reason)
{
    StopEndpoint();
    Super::EndPlay(reason);
}

void ULiberaLiveGameEndpointComponent::OnComponentDestroyed(bool destroyingHierarchy)
{
    StopEndpoint();
    Super::OnComponentDestroyed(destroyingHierarchy);
}

void ULiberaLiveGameEndpointComponent::TickComponent(float deltaTime, ELevelTick tickType, FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    PumpEndpoint();
}

FLiberaLiveGameSession* ULiberaLiveGameEndpointComponent::GetSession() const { return LiveGame ? LiveGame->GetSession() : nullptr; }

bool ULiberaLiveGameEndpointComponent::StartEndpoint()
{
    check(IsInGameThread());
    if (LiveGame) return true;
    if (!bDevelopmentOptIn) return false;
    if (const auto make = LiberaLivePreviewParts().MakeLiveGame) LiveGame = make(*this);
    else LastError = TEXT("This build has no live game.");
    return LiveGame.IsValid();
}

void ULiberaLiveGameEndpointComponent::PumpEndpoint()
{
    check(IsInGameThread());
    if (LiveGame) LiveGame->Pump();
}

void ULiberaLiveGameEndpointComponent::StopEndpoint()
{
    check(IsInGameThread());
    LiveGame.Reset();
}
