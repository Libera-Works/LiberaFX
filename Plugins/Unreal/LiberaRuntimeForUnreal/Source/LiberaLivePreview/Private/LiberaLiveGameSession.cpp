// Live Game on Unreal (#139): Core's host::LiveGameSession keeps slots, requests and completions; this file only makes,
// ends and counts the playbacks (a transient actor with a ULiberaEffectComponent each).
#include "LiberaLiveGameSession.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaLivePreviewParts.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectIterator.h"

namespace {

class FUnrealPlayback final : public liberafx::host::LiveGamePlayback
{
public:
    TStrongObjectPtr<ULiberaEffectComponent> component;
    TStrongObjectPtr<ULiberaSpawnableAsset> asset;
    TWeakObjectPtr<AActor> playbackOwner;
    ~FUnrealPlayback() override
    {
        check(IsInGameThread());
        if (IsValid(component.Get()))
        {
            component->Stop();
            component->DestroyComponent();
        }
        if (playbackOwner.IsValid()) playbackOwner->Destroy();
    }
    auto finish(double seconds) -> liberafx::Result override
    {
        return IsValid(component.Get()) ? static_cast<liberafx::Result>(component->Finish(static_cast<float>(seconds)))
                                         : liberafx::Result::InvalidHandle;
    }
    auto finished() const -> bool override { return !IsValid(component.Get()) || component->GetState() == ELiberaEffectState::Finished; }
    auto renderCount() const -> uint32_t override
    {
        return IsValid(component.Get()) ? static_cast<uint32_t>(FMath::Max(0, component->GetRenderObjectCount())) : 0;
    }
    void clearDebugDraw() override
    {
        if (IsValid(component.Get())) component->ClearPreviewDebugDraw();
    }
};

// Whether the game project can resolve an engine asset a transferred package references (missing: refuse).
bool LiberaGameHasAsset(liberafx::host::EngineAssetKind kind, const FString& identity,
    TConstArrayView<FLiberaSpawnableAssetBinding> bindings)
{
    check(IsInGameThread());
    // Same order as the renderer resolves: endpoint bindings, a loaded asset's resource overrides, then the path.
    for (const auto& binding : bindings)
        if (binding.Identity == identity && binding.Asset) return true;
    const auto resourceKind = kind == liberafx::host::EngineAssetKind::Model ? ELiberaPackageResourceKind::Model
        : kind == liberafx::host::EngineAssetKind::Texture ? ELiberaPackageResourceKind::Texture
        : ELiberaPackageResourceKind::Material;
    for (TObjectIterator<ULiberaSpawnableAsset> asset; asset; ++asset)
        if (asset->FindResourceOverride(identity, resourceKind)) return true;
    if (!FPackageName::IsValidObjectPath(identity)) return false;
    switch (kind)
    {
    case liberafx::host::EngineAssetKind::Model:
        return LoadObject<UStaticMesh>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    case liberafx::host::EngineAssetKind::Texture:
        return LoadObject<UTexture>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    default:
        return LoadObject<UMaterialInterface>(nullptr, *identity, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    }
}

} // namespace

struct FLiberaLiveGameSession::FImpl final : liberafx::host::LiveGameEngine
{
    TUniquePtr<liberafx::host::LiveGameSession> core;
    TWeakObjectPtr<AActor> owner;
    // Keep host bindings alive independently of asset GC while requests queue.
    TArray<TStrongObjectPtr<UObject>> retainedBindings;
    TArray<FLiberaSpawnableAssetBinding> bindings;
    bool closed = false;

    auto ready() const -> bool override { return owner.IsValid(); }
    // #141: an asset transfer is refused when the game project cannot resolve an engine asset it references.
    auto hasAsset(liberafx::host::EngineAssetKind kind, std::string_view identity) -> bool override
    {
        const auto text = FUTF8ToTCHAR(identity.data(), static_cast<int32>(identity.size()));
        return LiberaGameHasAsset(kind, FString(text.Length(), text.Get()), bindings);
    }
    auto create(const uint8_t* bytes, size_t count, bool debugDraw,
        std::unique_ptr<liberafx::host::LiveGamePlayback>& out, std::string& error) -> liberafx::Result override
    {
        auto candidate = std::make_unique<FUnrealPlayback>();
        candidate->asset.Reset(NewObject<ULiberaSpawnableAsset>(GetTransientPackage(), NAME_None, RF_Transient));
        auto result = candidate->asset->SetPackageBytes(TArray<uint8>(bytes, static_cast<int32>(count)));
        if (result != ELiberaRuntimeResult::Ok) return static_cast<liberafx::Result>(result);
        auto* world = owner->GetWorld();
        if (!world) return liberafx::Result::NotReady;
        auto spawn = FActorSpawnParameters{};
        spawn.Owner = owner.Get();
        spawn.ObjectFlags |= RF_Transient;
        auto* candidateActor = world->SpawnActor<AActor>(AActor::StaticClass(), owner->GetActorTransform(), spawn);
        if (!candidateActor) return liberafx::Result::NotReady;
        candidate->playbackOwner = candidateActor;
        // Candidate render resources are real but cannot become visible during preflight or failure, even while the
        // render thread runs independently; commit() shows the actor.
        candidateActor->SetActorHiddenInGame(true);
        auto* root = NewObject<USceneComponent>(candidateActor, NAME_None, RF_Transient);
        candidateActor->SetRootComponent(root);
        candidateActor->AddInstanceComponent(root);
        root->RegisterComponent();
        candidateActor->SetActorTransform(owner->GetActorTransform());
        if (owner->GetRootComponent())
            candidateActor->AttachToActor(owner.Get(), FAttachmentTransformRules::KeepWorldTransform);
        candidate->component.Reset(NewObject<ULiberaEffectComponent>(candidateActor, NAME_None, RF_Transient));
        auto* component = candidate->component.Get();
        if (!debugDraw) component->ClearPreviewDebugDraw();
        component->bAutoPlay = false;
        component->Package = candidate->asset.Get();
        component->AssetBindings = bindings;
        candidateActor->AddInstanceComponent(component);
        component->RegisterComponent();
        // Synchronous preflight and initial evaluation; the commit happens before the next frame is submitted.
        result = component->Play();
        // Nothing may wait here: a library that is not bound or not loaded yet refuses the request, and LastError names it.
        if (component->GetState() == ELiberaEffectState::Loading) result = ELiberaRuntimeResult::NotReady;
        if (result != ELiberaRuntimeResult::Ok)
        {
            error = TCHAR_TO_UTF8(*component->LastError);
            return static_cast<liberafx::Result>(result);
        }
        out = std::move(candidate);
        return liberafx::Result::Ok;
    }
    void commit(liberafx::host::LiveGamePlayback& playback) override
    {
        auto& unreal = static_cast<FUnrealPlayback&>(playback);
        if (unreal.playbackOwner.IsValid()) unreal.playbackOwner->SetActorHiddenInGame(false);
    }
};

FLiberaLiveGameSession::FLiberaLiveGameSession() = default;
FLiberaLiveGameSession::~FLiberaLiveGameSession()
{
    checkf(IsInGameThread() && (!impl || impl->closed),
        TEXT("Explicitly close or ShutdownAndForceDestroy a live session on the game thread before destruction."));
}
auto FLiberaLiveGameSession::Create(bool developmentOptIn, AActor* owner,
    const TArray<FLiberaSpawnableAssetBinding>& bindings, uint32 instanceCapacity, uint32 requestCapacity,
    uint64 maxOwnedBytes) -> TUniquePtr<FLiberaLiveGameSession>
{
    if (!IsInGameThread() || !developmentOptIn || !IsValid(owner)) return {};
    auto core = liberafx::host::LiveGameSession::create({instanceCapacity, requestCapacity, maxOwnedBytes});
    if (!core) return {};
    auto result = TUniquePtr<FLiberaLiveGameSession>(new FLiberaLiveGameSession);
    result->impl = MakeUnique<FImpl>();
    auto& state = *result->impl;
    state.core.Reset(core.release());
    state.owner = owner;
    state.bindings = bindings;
    for (const auto& binding : bindings)
        if (binding.Asset) state.retainedBindings.Emplace(binding.Asset.Get());
    return result;
}
auto FLiberaLiveGameSession::GetSessionId() const -> liberafx::SessionId { return impl->core->id(); }
auto FLiberaLiveGameSession::Core() -> liberafx::host::LiveGameSession& { return *impl->core; }
auto FLiberaLiveGameSession::Engine() -> liberafx::host::LiveGameEngine& { return *impl; }
auto FLiberaLiveGameSession::SubmitCreate(TConstArrayView<uint8> bytes, const FString& label, liberafx::RequestId& out)
    -> liberafx::Result
{
    return impl->core->submitCreate(bytes.GetData(), static_cast<size_t>(bytes.Num()), TCHAR_TO_UTF8(*label), out);
}
auto FLiberaLiveGameSession::SubmitReplace(liberafx::InstanceId target, TConstArrayView<uint8> bytes,
    liberafx::ReplacementPolicy policy, liberafx::RequestId& out) -> liberafx::Result
{
    return impl->core->submitReplace(target, bytes.GetData(), static_cast<size_t>(bytes.Num()), policy, out);
}
auto FLiberaLiveGameSession::SubmitDestroy(liberafx::InstanceId target, liberafx::RequestId& out) -> liberafx::Result
{ return impl->core->submitDestroy(target, out); }
auto FLiberaLiveGameSession::SubmitFinish(liberafx::InstanceId target, liberafx::RequestId& out, double seconds) -> liberafx::Result
{ return impl->core->submitFinish(target, out, seconds); }
auto FLiberaLiveGameSession::TakeCompletion(liberafx::RequestId request, FCompletion& out) -> liberafx::Result
{
    auto completion = liberafx::host::LiveGameCompletion{};
    const auto result = impl->core->takeCompletion(request, completion);
    if (result != liberafx::Result::Ok) return result;
    out.request = completion.request;
    out.instance = completion.instance;
    out.result = completion.result;
    out.error = UTF8_TO_TCHAR(completion.error.c_str());
    return result;
}
auto FLiberaLiveGameSession::Process(uint32 limit) -> liberafx::Result
{
    if (!IsInGameThread()) return liberafx::Result::InvalidArgument;
    return impl->core->process(*impl, limit);
}
auto FLiberaLiveGameSession::Resolve(liberafx::InstanceId target) const -> ULiberaEffectComponent*
{
    if (!IsInGameThread()) return nullptr;
    auto* playback = static_cast<FUnrealPlayback*>(impl->core->find(target));
    return playback ? playback->component.Get() : nullptr;
}
auto FLiberaLiveGameSession::List() const -> TArray<FLiveInstance>
{
    auto result = TArray<FLiveInstance>{};
    if (!IsInGameThread()) return result;
    for (const auto& live : impl->core->list())
        result.Add({live.id, UTF8_TO_TCHAR(live.label.c_str()), live.finished, static_cast<int32>(live.renderCount)});
    return result;
}
auto FLiberaLiveGameSession::ClearPreviewDebugDraw(liberafx::InstanceId target) -> liberafx::Result
{
    if (!IsInGameThread()) return liberafx::Result::InvalidArgument;
    auto* playback = impl->core->find(target); // exact session, incarnation, generation
    if (!playback) return liberafx::Result::InvalidHandle;
    playback->clearDebugDraw();
    return liberafx::Result::Ok;
}
auto FLiberaLiveGameSession::DisconnectPreviewDebugDraw() -> liberafx::Result
{
    if (!IsInGameThread()) return liberafx::Result::InvalidArgument;
    return impl->core->disconnectDebugDraw();
}
auto FLiberaLiveGameSession::AttachPreviewDebugDraw() -> liberafx::Result
{
    if (!IsInGameThread()) return liberafx::Result::InvalidArgument;
    return impl->core->attachDebugDraw();
}
auto FLiberaLiveGameSession::Close() -> liberafx::Result
{
    if (!IsInGameThread()) return liberafx::Result::InvalidArgument;
    const auto result = impl->core->close();
    if (result == liberafx::Result::Ok) impl->closed = true;
    return result;
}
auto FLiberaLiveGameSession::ShutdownAndForceDestroy() -> liberafx::Result
{
    if (!IsInGameThread()) return liberafx::Result::InvalidArgument;
    const auto result = impl->core->shutdown();
    if (result == liberafx::Result::Ok) impl->closed = true;
    return result;
}

namespace {

// The isolated local spool of an endpoint component: Core's host::LiveGameEndpoint speaks the protocol (#139).
class FLiberaLiveGame final : public ILiberaLiveGame
{
public:
    explicit FLiberaLiveGame(ULiberaLiveGameEndpointComponent& owner) : Owner(owner) {}
    ~FLiberaLiveGame() override
    {
        if (bOpen) Endpoint.close();
        if (Session) Session->ShutdownAndForceDestroy();
    }
    bool Open()
    {
        const auto& root = Owner.IsolatedSessionRoot;
        if (root.IsEmpty() || FPaths::IsRelative(root) || !IFileManager::Get().DirectoryExists(*root))
        {
            Owner.LastError = TEXT("Supply an existing absolute private isolated session root, never a project directory.");
            return false;
        }
        Session = FLiberaLiveGameSession::Create(true, Owner.GetOwner(), Owner.AssetBindings);
        if (!Session)
        {
            Owner.LastError = TEXT("Live endpoint requires a game-thread owner and explicit development opt-in.");
            return false;
        }
        bOpen = true;
        if (Endpoint.open(TCHAR_TO_UTF8(*root), "Unreal", Session->Core(), FPlatformProcess::GetCurrentProcessId()) != liberafx::Result::Ok)
        {
            Owner.LastError = UTF8_TO_TCHAR(Endpoint.lastError().c_str());
            return false;
        }
        Owner.EndpointDirectory = UTF8_TO_TCHAR(Endpoint.directory().c_str());
        return true;
    }
    void Pump() override
    {
        Endpoint.pump(Session->Engine());
        Owner.LastError = UTF8_TO_TCHAR(Endpoint.lastError().c_str());
    }
    FLiberaLiveGameSession* GetSession() override { return Session.Get(); }

private:
    ULiberaLiveGameEndpointComponent& Owner;
    TUniquePtr<FLiberaLiveGameSession> Session;
    liberafx::host::LiveGameEndpoint Endpoint;
    bool bOpen = false;
};

} // namespace

TSharedPtr<ILiberaLiveGame, ESPMode::NotThreadSafe> MakeLiberaLiveGame(ULiberaLiveGameEndpointComponent& owner)
{
    auto game = MakeShared<FLiberaLiveGame, ESPMode::NotThreadSafe>(owner);
    if (!game->Open()) return nullptr;
    return game;
}
