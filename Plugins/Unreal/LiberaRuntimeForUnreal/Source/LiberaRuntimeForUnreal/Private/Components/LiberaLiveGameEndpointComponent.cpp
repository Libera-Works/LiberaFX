// The isolated local Live Game spool on Unreal: Core's host::LiveGameEndpoint speaks the protocol (#139).
#include "LiberaLiveGameEndpointComponent.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

ULiberaLiveGameEndpointComponent::ULiberaLiveGameEndpointComponent()
{ PrimaryComponentTick.bCanEverTick = true; }
ULiberaLiveGameEndpointComponent::~ULiberaLiveGameEndpointComponent() = default;
void ULiberaLiveGameEndpointComponent::BeginPlay() { Super::BeginPlay(); StartEndpoint(); }
void ULiberaLiveGameEndpointComponent::EndPlay(const EEndPlayReason::Type reason) { StopEndpoint(); Super::EndPlay(reason); }
void ULiberaLiveGameEndpointComponent::OnComponentDestroyed(bool destroyingHierarchy)
{ StopEndpoint(); Super::OnComponentDestroyed(destroyingHierarchy); }
void ULiberaLiveGameEndpointComponent::TickComponent(float deltaTime, ELevelTick tickType, FActorComponentTickFunction* tickFunction)
{ Super::TickComponent(deltaTime, tickType, tickFunction); PumpEndpoint(); }
auto ULiberaLiveGameEndpointComponent::StartEndpoint() -> bool
{
    check(IsInGameThread());
    if (session) return true;
    if (!bDevelopmentOptIn) return false;
    if (IsolatedSessionRoot.IsEmpty() || FPaths::IsRelative(IsolatedSessionRoot) ||
        !IFileManager::Get().DirectoryExists(*IsolatedSessionRoot))
    { LastError = TEXT("Supply an existing absolute private isolated session root, never a project directory."); return false; }
    session = FLiberaLiveGameSession::Create(true, GetOwner(), AssetBindings);
    if (!session) { LastError = TEXT("Live endpoint requires a non-shipping game-thread owner and explicit development opt-in."); return false; }
    endpoint = MakeUnique<liberafx::host::LiveGameEndpoint>();
    const auto opened = endpoint->open(TCHAR_TO_UTF8(*IsolatedSessionRoot), "Unreal", session->Core(),
        FPlatformProcess::GetCurrentProcessId());
    if (opened != liberafx::Result::Ok)
    {
        LastError = UTF8_TO_TCHAR(endpoint->lastError().c_str());
        StopEndpoint();
        return false;
    }
    EndpointDirectory = UTF8_TO_TCHAR(endpoint->directory().c_str());
    return true;
}
void ULiberaLiveGameEndpointComponent::PumpEndpoint()
{
    check(IsInGameThread());
    if (!session || !endpoint) return;
    endpoint->pump(session->Engine());
    LastError = UTF8_TO_TCHAR(endpoint->lastError().c_str());
}
void ULiberaLiveGameEndpointComponent::StopEndpoint()
{
    check(IsInGameThread());
    if (endpoint) { endpoint->close(); endpoint.Reset(); }
    if (session) { session->ShutdownAndForceDestroy(); session.Reset(); }
}
