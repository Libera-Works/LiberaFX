#include "LiberaEditorConnectionComponent.h"
#include "Render/LiberaGraphics.h"
#include "LiberaEditorConnectionStatistics.h"
#include "Render/LiberaLodViews.h"
#include "Transport/LiberaQualityContext.h"
#include "Gpu/LiberaGpuDrawBoxes.h"

#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "LiberaEditorTransport.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "LiberaNativeState.h"
#include "LiberaSharedEffectWorld.h"
#include "liberafx/LivePreview.h"
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"
#include "Algo/AnyOf.h"
#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Engine/World.h"

/// One connection: the live preview library (liberafx/LivePreview.h) finds the editor, checks it, connects and reads its messages.
/// Here is what it asks of Unreal.
struct FLiberaEditorConnectionState final
{
    ULiberaEditorConnectionComponent& component;
    LiberaLivePreviewHandle preview = nullptr;
    TUniquePtr<FLiberaEditorTransport> transport;
    TArray<TUniquePtr<FLiberaEditorTransport>> closing; // their threads end by themselves
    double lastTick = FPlatformTime::Seconds();
    uint32 shownState = LIBERA_LIVE_PREVIEW_DISCONNECTED;
    FString failure; // why this side ends the connection after the running call
    bool showsEffect = false;
    bool testsWithoutSocket = false;
    uint64 testSocket = 0;

    liberafx::host::PreviewClockState previewClock;
    TWeakObjectPtr<ULiberaEffectComponent> target;
    double pendingTime = 0;
    bool pendingEvaluation = false;
    FString diagnostic;
    FLiberaPreviewStatistics statistics;
    // #179 preview motion: one owner transform per instance (host space, in the owner's own frame). Instance 0 moves
    // the target's owner (its relative transform before the motion is kept to restore it); Random scatter adds
    // transient copies of the target effect, each on its own actor, playing the same package and the same time.
    TArray<FTransform> previewInstances;
    bool previewInstancesDirty = false;
    bool hasPreviewBase = false;
    FTransform previewBaseRelative = FTransform::Identity;
    TArray<TWeakObjectPtr<ULiberaEffectComponent>> previewCopies;
    // #145: this connection set the editor's tier preview; closing it gives the game its Effects Quality back.
    bool qualityOverridden = false;
    bool lodDistanceOverridden = false;
    // #179: the target's Use Shared Simulation before the preview turned it on (restored when the preview closes).
    bool originalSharedSimulation = true;

    explicit FLiberaEditorConnectionState(ULiberaEditorConnectionComponent& owner) : component(owner), target(owner.Target) {}
    ~FLiberaEditorConnectionState();
    bool Create();
    LiberaLivePreviewStatus GetStatus() const;
    int64 GetSequence() const;
    bool HasPackage() const { return component.PreviewPackage != nullptr; }
    void Update();

    // The callbacks of the library.
    LiberaResult Open(uint64 socket, const char* host, uint32 port, const char* path);
    void Close(uint64 socket);
    LiberaResult AcceptPackage(TConstArrayView<uint8> bytes, bool playing, double rate, double time);
    LiberaResult SetPlayback(bool playing, double rate, double time);
    LiberaResult ApplyParameters(const char* json, uint64 length);
    LiberaResult SetInstances(const double* matrices, uint32 count);
    void Reset();
    void BeginEffect();
    void EndEffect(bool restorePackage);
    void CompileError(const FString& text);
    void ReadValues(const uint8* ids, uint32 count, double& time, LiberaLivePreviewValue* values);
    void AnswerRequest(const char* json, uint64 length);
};

namespace {
void DestroyPreviewCopies(FLiberaEditorConnectionState& state)
{
    for (const auto& weak : state.previewCopies)
    {
        if (auto* copy = weak.Get())
        {
            copy->Stop();
            if (auto* actor = copy->GetOwner()) actor->Destroy();
        }
    }
    state.previewCopies.Reset();
}

// Gives the target's owner back the transform it had before the preview moved it, and removes the copies.
void RestorePreviewInstances(FLiberaEditorConnectionState& state)
{
    DestroyPreviewCopies(state);
    if (state.hasPreviewBase)
    {
        if (auto* target = state.target.Get())
        {
            if (auto* owner = target->GetOwner())
            {
                if (auto* root = owner->GetRootComponent()) root->SetRelativeTransform(state.previewBaseRelative);
            }
        }
    }
    state.hasPreviewBase = false;
    state.previewInstances.Reset();
    state.previewInstancesDirty = false;
}

// Places instance 0 on the target's owner and one transient copy of the target per further instance. New copies start
// the package from the beginning together with the target (restarted when it is past 0), so the evaluation loop
// catches every instance up to the preview time in the same shared world frames (#179: they meet in World Fields).
bool SyncPreviewInstances(FLiberaEditorConnectionState& state, ULiberaSpawnableAsset* package, bool restartCopies)
{
    state.previewInstancesDirty = false;
    auto* target = state.target.Get();
    auto* owner = target ? target->GetOwner() : nullptr;
    auto* root = owner ? owner->GetRootComponent() : nullptr;
    if (!root || state.previewInstances.IsEmpty()) return true;
    if (!state.hasPreviewBase)
    {
        state.previewBaseRelative = root->GetRelativeTransform();
        state.hasPreviewBase = true;
    }
    root->SetRelativeTransform(state.previewInstances[0] * state.previewBaseRelative);
    const auto parentWorld = root->GetAttachParent() ? root->GetAttachParent()->GetComponentTransform() : FTransform::Identity;
    const auto baseWorld = state.previewBaseRelative * parentWorld;
    const auto wanted = state.previewInstances.Num() - 1;
    const auto recreate = restartCopies || state.previewCopies.Num() != wanted;
    if (recreate) DestroyPreviewCopies(state);
    auto* world = target->GetWorld();
    // Every instance starts again here (a program, or a new set of copies): the preview's world starts over too.
    if (restartCopies || (recreate && wanted > 0 && target->GetPreviewTime() > 0)) LiberaSharedEffects::ResetSharedWorld(world);
    auto created = false;
    for (auto index = 0; index < wanted; ++index)
    {
        const auto transform = state.previewInstances[index + 1] * baseWorld;
        if (index < state.previewCopies.Num())
        {
            if (auto* copy = state.previewCopies[index].Get())
            {
                if (auto* actor = copy->GetOwner()) actor->SetActorTransform(transform);
            }
            continue;
        }
        if (!world || !package) return true;
        auto parameters = FActorSpawnParameters{};
        parameters.ObjectFlags |= RF_Transient;
        parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* actor = world->SpawnActor<AActor>(AActor::StaticClass(), transform, parameters);
        if (!actor) return false;
        auto* actorRoot = NewObject<USceneComponent>(actor, TEXT("LiberaPreviewRoot"), RF_Transient);
        actor->SetRootComponent(actorRoot);
        actorRoot->RegisterComponent();
        actor->SetActorTransform(transform);
        auto* copy = NewObject<ULiberaEffectComponent>(actor, NAME_None, RF_Transient, target);
        // #209: the template copied the target's attachment; the copy hangs on its own root, offset as the target is
        // from its actor's root.
        copy->SetupAttachment(actorRoot);
        copy->SetRelativeTransform(target->GetAttachParent() == root ? target->GetRelativeTransform() : FTransform::Identity);
        copy->bAutoPlay = false;
        copy->bUseSharedSimulation = true;
        copy->RegisterComponent();
        copy->Stop();
        state.previewCopies.Add(copy);
        copy->bKeepsPreviewReport = true;
        copy->DrawBoxes = target->DrawBoxes;
        if (copy->SetPackage(package) != ELiberaRuntimeResult::Ok) return false;
        copy->TimeScale = target->TimeScale;
        if (copy->Restart() != ELiberaRuntimeResult::Ok) return false;
        // The new copy catches up to the preview time on the next evaluation, also while paused.
        state.pendingEvaluation = state.pendingEvaluation || state.HasPackage();
        created = true;
    }
    if (created && target->Package == package && target->GetPreviewTime() > 0)
    {
        if (target->Restart() != ELiberaRuntimeResult::Ok) return false;
        state.previewClock = {};
    }
    return true;
}

FLiberaEditorConnectionState& StateOf(void* user) { return *static_cast<FLiberaEditorConnectionState*>(user); }

FString TextOf(const char* text, uint64 length)
{
    const auto converted = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(text), static_cast<int32>(length));
    return FString(converted.Length(), converted.Get());
}

const TCHAR* ProblemText(uint32 problem)
{
    switch (problem)
    {
    case LIBERA_LIVE_PREVIEW_NO_EDITOR: return TEXT("No Libera instance found. Search again or paste connection information.");
    case LIBERA_LIVE_PREVIEW_TOO_MANY_EDITORS: return TEXT("Too many Libera instances run on this PC. Paste connection information instead.");
    case LIBERA_LIVE_PREVIEW_NO_DISCOVERY: return TEXT("Libera is found by itself on Windows only. Paste connection information instead.");
    case LIBERA_LIVE_PREVIEW_BAD_TEST_PIPE: return TEXT("The discovery pipe of the test is not valid.");
    case LIBERA_LIVE_PREVIEW_BAD_INVITATION: return TEXT("Invalid host, port, access token, or certificate fingerprint.");
    case LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE: return TEXT("The certificate is not the one of the invited editor. Copy the connection information again.");
    case LIBERA_LIVE_PREVIEW_COULD_NOT_CONNECT: return TEXT("Could not connect to the editor.");
    case LIBERA_LIVE_PREVIEW_CONNECTION_LOST: return TEXT("The connection to the editor was lost.");
    case LIBERA_LIVE_PREVIEW_BAD_MESSAGE: return TEXT("The editor sent a message that this version does not take.");
    default: return TEXT("Disconnected.");
    }
}

FString StateText(const LiberaLivePreviewStatus& status)
{
    switch (status.state)
    {
    case LIBERA_LIVE_PREVIEW_SEARCHING: return TEXT("Finding Libera on this PC...");
    case LIBERA_LIVE_PREVIEW_CHOOSE: return TEXT("Multiple Libera instances found. Select one explicitly.");
    case LIBERA_LIVE_PREVIEW_CONNECTING: return TEXT("Connecting to the editor using certificate-pinned TLS.");
    case LIBERA_LIVE_PREVIEW_CONNECTED: return TEXT("Connected");
    case LIBERA_LIVE_PREVIEW_RECONNECTING:
        return FString::Printf(TEXT("The connection was lost. Connecting again (%u of %u)..."), status.attempt, status.attemptCount);
    default: return ProblemText(status.problem);
    }
}
}

FLiberaEditorConnectionState::~FLiberaEditorConnectionState()
{
    showsEffect = false; // the component may be half gone
    // The threads of the sockets use the library: they end first.
    transport.Reset();
    closing.Reset();
    libera_live_preview_destroy(preview);
}

bool FLiberaEditorConnectionState::Create()
{
    const auto viewerName = FTCHARToUTF8(*(FString(FApp::GetProjectName()) +
        (component.GetOwner() ? TEXT(" / ") + component.GetOwner()->GetName() : FString{})));
    const auto viewerId = FTCHARToUTF8(*component.ViewerId.ToString(EGuidFormats::DigitsWithHyphensLower));
    const auto engineVersion = FTCHARToUTF8(*FEngineVersion::Current().ToString());
    const auto platform = FTCHARToUTF8(ANSI_TO_TCHAR(FPlatformProperties::PlatformName()));
    const auto renderer = LiberaRendererId(component.GetWorld()); // #391
    auto settings = LiberaLivePreviewSettings{};
    settings.structSize = sizeof(settings);
    settings.engine = "Unreal";
    settings.previewCapability = "unrealPackagePreview";
    settings.maximumMessage = FLiberaEditorTransport::MaximumMessage;
#if WITH_EDITOR
    const char* const capabilities[] = {"values", "statistics", "assets", "thumbnails", "resourceIdentity"};
    settings.role = "editor";
    settings.viewerName = reinterpret_cast<const char*>(viewerName.Get());
    settings.viewerId = reinterpret_cast<const char*>(viewerId.Get());
    settings.engineVersion = reinterpret_cast<const char*>(engineVersion.Get());
    settings.platform = reinterpret_cast<const char*>(platform.Get());
    settings.renderer = renderer.c_str();
#else
    const char* const capabilities[] = {"values", "statistics"};
    settings.role = "runtime";
#endif
    settings.capabilities = capabilities;
    settings.capabilityCount = UE_ARRAY_COUNT(capabilities);

    auto engine = LiberaLivePreviewEngine{};
    engine.structSize = sizeof(engine);
    engine.user = this;
    engine.open = [](void* user, uint64_t socket, const char* host, uint32_t port, const char* path, const char*) -> LiberaResult
        { return StateOf(user).Open(socket, host, port, path); };
    engine.send = [](void* user, uint64_t, const char* text, uint64_t length) -> LiberaResult
    {
        auto& state = StateOf(user);
        return state.testsWithoutSocket || (state.transport && state.transport->Send(text, length)) ? LIBERA_OK : LIBERA_BUSY;
    };
    engine.close = [](void* user, uint64_t socket) { StateOf(user).Close(socket); };
    engine.acceptPackage = [](void* user, const uint8_t* bytes, uint64_t count, uint32_t playing, double rate, double time, char* error,
        uint64_t capacity) -> LiberaResult
    {
        auto& state = StateOf(user);
        const auto result = state.AcceptPackage(TConstArrayView<uint8>(bytes, static_cast<int32>(count)), playing != 0, rate, time);
        if (result != LIBERA_OK && capacity > 0)
            FCStringAnsi::Strncpy(error, TCHAR_TO_UTF8(*state.diagnostic), static_cast<SIZE_T>(capacity));
        return result;
    };
    engine.setPlayback = [](void* user, uint32_t playing, double rate, double time) -> LiberaResult
        { return StateOf(user).SetPlayback(playing != 0, rate, time); };
    engine.applyParameters = [](void* user, const char* json, uint64_t length) -> LiberaResult
        { return StateOf(user).ApplyParameters(json, length); };
    engine.reset = [](void* user) { StateOf(user).Reset(); };
    engine.ended = [](void* user) { StateOf(user).EndEffect(true); };
    engine.setInstances = [](void* user, const double* matrices, uint32_t count) -> LiberaResult
        { return StateOf(user).SetInstances(matrices, count); };
    engine.setQuality = [](void* user, int32_t tier) // #109 editor tier preview: -1 returns to Effects Quality
    {
        SetLiberaQualityOverride(tier);
        StateOf(user).qualityOverridden = tier >= 0;
    };
    engine.setLodDistance = [](void* user, double metres) // #146/#185 editor LOD preview for every view
    {
        LiberaLodViews::SetDistanceOverride(metres);
        StateOf(user).lodDistanceOverridden = metres >= 0;
    };
    engine.sendSignals = [](void*, const uint8_t*, uint32_t, double) {}; // the editor does not offer it for Unreal
    engine.compileError = [](void* user, const char* text, uint64_t length) { StateOf(user).CompileError(TextOf(text, length)); };
    engine.readValues = [](void* user, const uint8_t* ids, uint32_t count, double* time, LiberaLivePreviewValue* values)
        { StateOf(user).ReadValues(ids, count, *time, values); };
    engine.readStatistics = [](void* user, LiberaLivePreviewStatistics* out)
    {
        auto& state = StateOf(user);
        auto effects = TArray<const ULiberaEffectComponent*>{state.target.Get()};
        for (const auto& copy : state.previewCopies) effects.Add(copy.Get());
        state.statistics.Read(effects);
        *out = state.statistics.View;
    };
    engine.answerRequest = [](void* user, const char* json, uint64_t length) { StateOf(user).AnswerRequest(json, length); };
    return libera_live_preview_create(&settings, &engine, &preview) == LIBERA_OK;
}

LiberaLivePreviewStatus FLiberaEditorConnectionState::GetStatus() const
{
    auto status = LiberaLivePreviewStatus{};
    status.structSize = sizeof(status);
    libera_live_preview_status(preview, &status);
    return status;
}

int64 FLiberaEditorConnectionState::GetSequence() const
{
    return static_cast<int64>(FMath::Min(GetStatus().messageSequence, static_cast<uint64>(MAX_int64)));
}

void FLiberaEditorConnectionState::Update()
{
    const auto now = FPlatformTime::Seconds(); // not the time of the game, which may stand still
    libera_live_preview_tick(preview, FMath::Max(now - lastTick, 0.0));
    lastTick = now;
    if (transport) transport->ReadOn();
    closing.RemoveAll([](const auto& socket) { return socket->IsOver(); });
}

LiberaResult FLiberaEditorConnectionState::Open(uint64 socket, const char* host, uint32 port, const char* path)
{
    BeginEffect();
#if WITH_DEV_AUTOMATION_TESTS
    if (testsWithoutSocket)
    {
        testSocket = socket;
        char token[65] = {};
        const auto checked = libera_live_preview_check_certificate(preview, socket, reinterpret_cast<const uint8*>("abc"), 3, token);
        return checked == LIBERA_OK ? libera_live_preview_socket_opened(preview, socket) : checked;
    }
#endif
    transport = MakeUnique<FLiberaEditorTransport>(preview, socket);
    return transport->Open(UTF8_TO_TCHAR(host), port, path) ? LIBERA_OK : LIBERA_NOT_READY;
}

void FLiberaEditorConnectionState::Close(uint64 socket)
{
    if (!transport || transport->GetSocket() != socket) return;
    transport->Close();
    closing.Add(MoveTemp(transport));
}

// #179: the previewed effect and its copies advance in their world's shared effect world, like game instances, so
// they write and read World Fields together. The editor's isolated preview scene is not a game world; it joins too.
void FLiberaEditorConnectionState::BeginEffect()
{
    auto* effect = target.Get();
    if (showsEffect || !effect) return;
    showsEffect = true;
    component.OriginalPackage = effect->Package;
    LiberaSharedEffects::EnableSharedWorld(effect->GetWorld());
    originalSharedSimulation = effect->bUseSharedSimulation;
    effect->bUseSharedSimulation = true;
    component.AddTickPrerequisiteComponent(effect);
}

void FLiberaEditorConnectionState::EndEffect(bool restorePackage)
{
    if (!showsEffect) return;
    showsEffect = false;
    pendingEvaluation = false;
    RestorePreviewInstances(*this);
    if (auto* effect = target.Get())
    {
        component.RemoveTickPrerequisiteComponent(effect);
        effect->bUseSharedSimulation = originalSharedSimulation;
        if (restorePackage && component.PreviewPackage && effect->Package == component.PreviewPackage)
        {
            effect->Stop();
            effect->SetPackage(component.OriginalPackage.Get());
        }
    }
    component.PreviewPackage = nullptr;
    component.OriginalPackage = nullptr;
    if (qualityOverridden) SetLiberaQualityOverride(-1);
    if (lodDistanceOverridden) LiberaLodViews::SetDistanceOverride(-1);
    qualityOverridden = lodDistanceOverridden = false;
}

LiberaResult FLiberaEditorConnectionState::AcceptPackage(TConstArrayView<uint8> bytes, bool playing, double rate, double time)
{
    auto* effect = target.Get();
    if (!effect || !effect->IsRegistered())
    {
        failure = TEXT("The preview target is no longer registered.");
        return LIBERA_NOT_READY;
    }
    if (!component.PreviewPackage && effect->Package != component.OriginalPackage) component.OriginalPackage = effect->Package;
    auto* candidate = NewObject<ULiberaSpawnableAsset>(&component);
    auto result = candidate->SetPackageBytes(bytes);
    if (result == ELiberaRuntimeResult::Ok)
    {
        effect->Stop();
        result = effect->SetPackage(candidate);
    }
    if (result == ELiberaRuntimeResult::Ok)
    {
        effect->TimeScale = rate;
        effect->bKeepsPreviewReport = true;
        effect->DrawBoxes = MakeShared<FLiberaGpuDrawBoxLog, ESPMode::ThreadSafe>(); // #413: a new program starts with nothing
        result = effect->Restart();
        // The editor is told at once what the effect waits for (LastError), instead of a preview that never moves.
        if (effect->GetState() == ELiberaEffectState::Loading) result = ELiberaRuntimeResult::NotReady;
    }
    const auto sequence = GetSequence();
    component.LastResult = result;
    if (result != ELiberaRuntimeResult::Ok)
    {
        pendingEvaluation = false;
        diagnostic = effect->LastError.IsEmpty() ? TEXT("Runtime rejected the compiled .lfxp effect package.") : effect->LastError;
        component.OnPreviewUpdated.Broadcast(result, sequence);
        return static_cast<LiberaResult>(ToNativeResult(result));
    }
    component.PreviewPackage = candidate;
    if (!SyncPreviewInstances(*this, candidate, true))
    {
        failure = TEXT("Could not place the preview instances.");
        return LIBERA_NOT_READY;
    }
    previewClock = {};
    diagnostic.Reset();
    pendingTime = time;
    pendingEvaluation = true;
    component.bEditorPlaying = playing;
    component.LastAppliedSequence = sequence;
    component.OnPreviewProgramChanged.Broadcast(result, sequence);
    if (component.State.Get() == this) component.OnPreviewUpdated.Broadcast(result, sequence);
    return LIBERA_OK;
}

LiberaResult FLiberaEditorConnectionState::SetPlayback(bool playing, double rate, double time)
{
    auto* effect = target.Get();
    if (!effect || !effect->IsRegistered() || !component.PreviewPackage || effect->Package != component.PreviewPackage)
    {
        failure = TEXT("The active .lfxp preview target is no longer available.");
        return LIBERA_NOT_READY;
    }
    effect->TimeScale = rate;
    if (playing && (!effect->IsPlaying() || effect->IsPaused()))
    {
        const auto result = effect->Play();
        if (result != ELiberaRuntimeResult::Ok)
        {
            component.LastResult = result;
            diagnostic = effect->LastError;
            component.OnPreviewUpdated.Broadcast(result, component.LastAppliedSequence);
            return LIBERA_NOT_READY;
        }
    }
    for (const auto& weak : previewCopies)
    {
        if (auto* copy = weak.Get())
        {
            copy->TimeScale = rate;
            if (playing && (!copy->IsPlaying() || copy->IsPaused())) copy->Play();
        }
    }
    diagnostic.Reset();
    pendingTime = time;
    pendingEvaluation = true;
    component.bEditorPlaying = playing;
    component.LastAppliedSequence = GetSequence();
    component.LastResult = ELiberaRuntimeResult::Ok;
    component.OnPreviewUpdated.Broadcast(component.LastResult, component.LastAppliedSequence);
    return LIBERA_OK;
}

LiberaResult FLiberaEditorConnectionState::ApplyParameters(const char* json, uint64 length)
{
    auto* effect = target.Get();
    if (!effect || !effect->IsRegistered() || !component.PreviewPackage || effect->Package != component.PreviewPackage)
    {
        failure = TEXT("Parameter delta requires the active .lfxp preview package.");
        return LIBERA_NOT_READY;
    }
    auto updates = std::vector<liberafx::host::ParameterDeltaUpdate>{};
    auto result = ToLiberaResult(liberafx::host::parseParameterDeltaJson(json, static_cast<std::size_t>(length), updates));
    for (const auto& weak : previewCopies)
        if (auto* copy = weak.Get(); copy && result == ELiberaRuntimeResult::Ok) result = copy->SetNodeParameters(updates.data(), updates.size());
    if (result == ELiberaRuntimeResult::Ok) result = effect->SetNodeParameters(updates.data(), updates.size());
    component.LastResult = result;
    if (result == ELiberaRuntimeResult::Ok)
    {
        component.LastAppliedSequence = GetSequence();
        diagnostic.Reset();
    }
    else diagnostic = FString::Printf(TEXT("Runtime rejected parameter_delta (result %d)."), static_cast<int32>(ToNativeResult(result)));
    component.OnPreviewUpdated.Broadcast(result, component.LastAppliedSequence);
    return static_cast<LiberaResult>(ToNativeResult(result));
}

LiberaResult FLiberaEditorConnectionState::SetInstances(const double* matrices, uint32 count)
{
    auto* effect = target.Get();
    auto instances = TArray<FTransform>{};
    for (auto index = 0u; effect && index < count; ++index)
    {
        const auto* lanes = matrices + index * 16;
        const auto basis = liberafx::CoordinateBasis{{effect->EffectAxes.X, effect->EffectAxes.Y, effect->EffectAxes.Z}, effect->HostUnitsPerMetre};
        double host[16] = {};
        if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Transform, true, lanes, 16, host) != liberafx::Result::Ok)
            return LIBERA_INVALID_ARGUMENT;
        // Effect matrices are row-major column-vector; FMatrix is row-vector.
        auto matrix = FMatrix{};
        for (auto row = 0; row < 4; ++row)
            for (auto column = 0; column < 4; ++column)
                matrix.M[column][row] = host[row * 4 + column];
        instances.Add(FTransform(matrix));
    }
    previewInstances = MoveTemp(instances);
    previewInstancesDirty = true;
    if (SyncPreviewInstances(*this, component.PreviewPackage, false)) return LIBERA_OK;
    failure = TEXT("Could not place the preview instances.");
    return LIBERA_NOT_READY;
}

void FLiberaEditorConnectionState::Reset()
{
    pendingEvaluation = false;
    RestorePreviewInstances(*this);
    if (auto* effect = target.Get()) effect->Stop();
}

void FLiberaEditorConnectionState::CompileError(const FString& text)
{
    pendingEvaluation = false;
    diagnostic = TEXT("Editor compilation failed: ") + text;
    component.LastResult = ELiberaRuntimeResult::UnsupportedBinary;
    component.OnPreviewUpdated.Broadcast(component.LastResult, GetSequence());
}

void FLiberaEditorConnectionState::ReadValues(const uint8* ids, uint32 count, double& time, LiberaLivePreviewValue* values)
{
    const auto* effect = target.Get();
    if (!effect) return;
    time = effect->GetEffectTime();
    for (auto index = 0u; index < count; ++index)
    {
        auto value = FVector4{};
        auto width = int32{};
        if (effect->ReadRootValue(LiberaNodeIdOf(ids + index * 16), value, width) != ELiberaRuntimeResult::Ok) continue;
        values[index].componentCount = static_cast<uint32>(FMath::Clamp(width, 0, 4));
        for (auto lane = 0u; lane < values[index].componentCount; ++lane) values[index].components[lane] = value[lane];
    }
}

void FLiberaEditorConnectionState::AnswerRequest(const char* json, uint64 length)
{
    if (length > 1024 * 1024)
    {
        component.QueueEditorMessage(TEXT("{\"type\":\"asset_result\",\"error\":\"Scene request exceeds the 1 MiB limit.\"}"));
        return;
    }
    const auto request = TextOf(json, length);
    auto object = TSharedPtr<FJsonObject>{};
    auto type = FString{};
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(request), object) || !object || !object->TryGetStringField(TEXT("type"), type))
        return;
    const auto known = {TEXT("asset_catalog"), TEXT("asset_details"), TEXT("asset_thumbnail"), TEXT("asset_mesh"), TEXT("resource_identity_project"),
        TEXT("resource_identity_probe"), TEXT("resource_identity_schema"), TEXT("resource_identity_deliver")};
    if (!Algo::AnyOf(known, [&type](const TCHAR* name) { return type == name; })) return;
    if (component.EditorAssetRequestHandler)
    {
        const auto response = component.EditorAssetRequestHandler(request);
        if (!response.IsEmpty()) component.QueueEditorMessage(response);
    }
    else component.QueueEditorMessage(TEXT("{\"type\":\"asset_result\",\"error\":\"Unreal asset discovery is unavailable.\"}"));
}

ULiberaEditorConnectionComponent::ULiberaEditorConnectionComponent()
{
    PrimaryComponentTick.bCanEverTick = true;
    PrimaryComponentTick.bStartWithTickEnabled = false;
}

ULiberaEditorConnectionComponent::~ULiberaEditorConnectionComponent() = default;

void ULiberaEditorConnectionComponent::BeginPlay()
{
    Super::BeginPlay();
    if (bAutoConnect) ConnectToEditor();
}

void ULiberaEditorConnectionComponent::EndPlay(const EEndPlayReason::Type endPlayReason)
{
    CloseConnection(true);
    Super::EndPlay(endPlayReason);
}

void ULiberaEditorConnectionComponent::OnUnregister()
{
    CloseConnection(true);
    Super::OnUnregister();
}

void ULiberaEditorConnectionComponent::BeginDestroy()
{
    State.Reset();
    Super::BeginDestroy();
}

bool ULiberaEditorConnectionComponent::BeginConnection()
{
    check(IsInGameThread());
    DisconnectFromEditor();
    if (!Target && GetOwner()) Target = GetOwner()->FindComponentByClass<ULiberaEffectComponent>();
    if (!IsRegistered() || !Target || !Target->IsRegistered())
    {
        Status = TEXT("A registered Libera Effect component is required for .lfxp preview.");
        return false;
    }
    auto candidate = MakeShared<FLiberaEditorConnectionState, ESPMode::NotThreadSafe>(*this);
    if (!candidate->Create())
    {
        Status = TEXT("The live preview could not start.");
        return false;
    }
    State = MoveTemp(candidate);
    LastResult = ELiberaRuntimeResult::NotReady;
    LastAppliedSequence = 0;
    SetComponentTickEnabled(true);
    return true;
}

bool ULiberaEditorConnectionComponent::ConnectToEditor()
{
    auto text = FString{};
    auto writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&text);
    writer->WriteObjectStart();
    writer->WriteValue(TEXT("type"), TEXT("liberafx_preview_connection"));
    writer->WriteValue(TEXT("version"), 1);
    writer->WriteValue(TEXT("host"), Host);
    writer->WriteValue(TEXT("port"), Port);
    writer->WriteValue(TEXT("accessToken"), AccessToken);
    writer->WriteValue(TEXT("certificateFingerprint"), CertificateFingerprint);
    writer->WriteObjectEnd();
    writer->Close();
    if (ConnectWithInvitation(text)) return true;
    if (!State && Status == ProblemText(LIBERA_LIVE_PREVIEW_NO_PROBLEM)) Status = ProblemText(LIBERA_LIVE_PREVIEW_COULD_NOT_CONNECT);
    return false;
}

bool ULiberaEditorConnectionComponent::ConnectWithInvitation(const FString& invitation)
{
    const auto text = FTCHARToUTF8(*invitation);
    auto parsed = liberafx::host::PreviewConnectionInvitation{};
    auto error = std::string{};
    if (!liberafx::host::parsePreviewConnectionInvitation(text.Get(), static_cast<std::size_t>(text.Length()), parsed, error))
    {
        Status = ProblemText(LIBERA_LIVE_PREVIEW_BAD_INVITATION);
        return false;
    }
    if (!BeginConnection()) return false;
    libera_live_preview_connect_invitation(State->preview, text.Get(), static_cast<uint64>(text.Length()), nullptr);
    return ReadConnectionStatus();
}

bool ULiberaEditorConnectionComponent::FindEditor(const FString& testPipe)
{
    if (!BeginConnection()) return false;
    libera_live_preview_discover(State->preview, testPipe.IsEmpty() ? nullptr : TCHAR_TO_UTF8(*testPipe));
    return ReadConnectionStatus();
}

auto ULiberaEditorConnectionComponent::GetFoundEditors() const -> TArray<FFoundEditor>
{
    auto found = TArray<FFoundEditor>{};
    const auto count = State ? State->GetStatus().candidateCount : 0;
    for (auto index = 0u; index < count; ++index)
    {
        auto candidate = LiberaLivePreviewCandidate{};
        candidate.structSize = sizeof(candidate);
        if (libera_live_preview_candidate(State->preview, index, &candidate) == LIBERA_OK)
            found.Add({UTF8_TO_TCHAR(candidate.pipeName), candidate.processId});
    }
    return found;
}

bool ULiberaEditorConnectionComponent::SelectEditor(const FString& pipeName)
{
    return State && libera_live_preview_select(State->preview, TCHAR_TO_UTF8(*pipeName)) == LIBERA_OK && ReadConnectionStatus();
}

bool ULiberaEditorConnectionComponent::IsSearching() const
{
    return State && State->GetStatus().state == LIBERA_LIVE_PREVIEW_SEARCHING;
}

#if WITH_DEV_AUTOMATION_TESTS
bool ULiberaEditorConnectionComponent::BeginPreviewForTest()
{
    if (State || !BeginConnection()) return false;
    State->testsWithoutSocket = true;
    // The library checks the bytes of the certificate, whatever they are: SHA-256 of "abc".
    const auto invitation = FString::Printf(TEXT("{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\",\"port\":8766,")
        TEXT("\"accessToken\":\"%s\",\"certificateFingerprint\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\"}"),
        *FString::ChrN(64, TEXT('a')));
    const auto text = FTCHARToUTF8(*invitation);
    libera_live_preview_connect_invitation(State->preview, text.Get(), static_cast<uint64>(text.Length()), nullptr);
    State->Update();
    return ReadConnectionStatus() && bIsConnected;
}

bool ULiberaEditorConnectionComponent::ApplyMessageForTest(TConstArrayView<uint8> message)
{
    const auto state = State;
    if (!state || libera_live_preview_socket_received(state->preview, state->testSocket, message.GetData(), message.Num(), 0) != LIBERA_OK)
        return false;
    state->Update();
    return State == state && ReadConnectionStatus();
}

int32 ULiberaEditorConnectionComponent::PreviewInstanceCountForTest() const
{
    return State && State->target.IsValid() ? 1 + State->previewCopies.Num() : 0;
}

ULiberaEffectComponent* ULiberaEditorConnectionComponent::PreviewInstanceForTest(int32 index) const
{
    if (!State) return nullptr;
    if (index == 0) return State->target.Get();
    return State->previewCopies.IsValidIndex(index - 1) ? State->previewCopies[index - 1].Get() : nullptr;
}
#endif

void ULiberaEditorConnectionComponent::CloseConnection(bool restoreEffect)
{
    check(IsInGameThread());
    if (const auto previous = MoveTemp(State))
    {
        previous->EndEffect(restoreEffect);
        libera_live_preview_disconnect(previous->preview);
        SetComponentTickEnabled(false);
    }
    bIsConnected = false;
    bEditorPlaying = false;
}

/// Shows how the connection is. False when it is over.
bool ULiberaEditorConnectionComponent::ReadConnectionStatus()
{
    const auto state = State;
    if (!state) return false;
    const auto status = state->GetStatus();
    auto text = StateText(status);
    if (status.state != state->shownState)
    {
        state->shownState = status.state;
        UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview: %s"), *text);
    }
    bIsConnected = status.state == LIBERA_LIVE_PREVIEW_CONNECTED;
    if (status.state == LIBERA_LIVE_PREVIEW_DISCONNECTED || !state->failure.IsEmpty())
    {
        if (!state->failure.IsEmpty()) text = state->failure;
        CloseConnection(true);
        Status = MoveTemp(text);
        return false;
    }
    Status = bIsConnected && !state->diagnostic.IsEmpty() ? state->diagnostic : MoveTemp(text);
    return true;
}

void ULiberaEditorConnectionComponent::DisconnectFromEditor()
{
    CloseConnection(true);
    Status = ProblemText(LIBERA_LIVE_PREVIEW_NO_PROBLEM);
}

void ULiberaEditorConnectionComponent::RequestSnapshot()
{
    check(IsInGameThread());
    if (State) libera_live_preview_request_package(State->preview);
}

void ULiberaEditorConnectionComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    const auto state = State; // a callback may disconnect
    if (!state) return;
    state->Update();
    if (State != state || !ReadConnectionStatus()) return;
    // #179: outside a game world nothing else advances the frames the preview's instances queued (the editor preview
    // session ticks the target before this component); a game world advances them after its actors' tick.
    if (auto* queued = state->target.Get(); queued && queued->GetWorld() && !queued->GetWorld()->IsGameWorld())
    {
        LiberaSharedEffects::AdvanceNow(queued->GetWorld());
    }
    if (state->pendingEvaluation)
    {
        auto target = state->target.Get();
        if (!target || !target->IsRegistered() || !PreviewPackage || target->Package != PreviewPackage)
        {
            Status = TEXT("The active .lfxp preview target is no longer available.");
            CloseConnection(false);
            return;
        }
        auto needsRestart = false;
        auto stepDelta = 1.0 / 60.0;
        auto stepCount = 0;
        liberafx::host::computePreviewTimeStep(state->previewClock, state->pendingTime,
            target->GetPreviewTime(), bEditorPlaying, needsRestart, stepDelta, stepCount);
        auto result = ELiberaRuntimeResult::Ok;
        auto* world = target->GetWorld();
        // Frames the instances queued before this evaluation (a game world ticks the target too) go first.
        LiberaSharedEffects::AdvanceNow(world);
        if (needsRestart)
        {
            LiberaSharedEffects::ResetSharedWorld(world);
            result = target->Restart();
            for (const auto& weak : state->previewCopies)
            {
                if (auto* copy = weak.Get(); copy && result == ELiberaRuntimeResult::Ok) result = copy->Restart();
            }
        }
        // #179 every instance takes the same steps toward the preview time, all of a step in one shared world frame,
        // so the copies and the target write and read World Fields together as game instances do.
        auto instances = TArray<ULiberaEffectComponent*, TInlineAllocator<8>>{target};
        for (const auto& weak : state->previewCopies)
        {
            if (auto* copy = weak.Get()) instances.Add(copy);
        }
        for (auto step = 0; result == ELiberaRuntimeResult::Ok && step < stepCount; ++step)
        {
            auto stepped = false;
            for (auto* instance : instances)
            {
                if (instance->GetPreviewTime() + 1e-5 >= state->pendingTime || instance->GetState() == ELiberaEffectState::Finished) continue;
                if ((!instance->IsPlaying() || instance->IsPaused()))
                {
                    result = instance->Play();
                    if (result != ELiberaRuntimeResult::Ok) break;
                }
                const auto stepTime = FMath::Min(stepDelta, state->pendingTime - instance->GetPreviewTime());
                instance->TickComponent(static_cast<float>(stepTime), LEVELTICK_All, &instance->PrimaryComponentTick);
                stepped = true;
            }
            if (result != ELiberaRuntimeResult::Ok || !stepped) break;
            LiberaSharedEffects::AdvanceNow(world);
            for (auto* instance : instances)
            {
                if (instance->LastResult != ELiberaRuntimeResult::Ok)
                {
                    result = instance->LastResult;
                    break;
                }
            }
        }
        if (result != ELiberaRuntimeResult::Ok)
        {
            state->diagnostic = target->LastError.IsEmpty()
                ? TEXT("Runtime failed while evaluating the .lfxp preview time.")
                : target->LastError;
            Status = state->diagnostic;
            LastResult = result;
            state->pendingEvaluation = false;
            libera_live_preview_effect_stopped(state->preview);
            OnPreviewUpdated.Broadcast(result, LastAppliedSequence);
            return;
        }
        if (target->GetPreviewTime() + 1e-5 >= state->pendingTime || target->GetState() == ELiberaEffectState::Finished || stepCount == 0)
        {
            state->pendingEvaluation = false;
            if (!bEditorPlaying && target->IsPlaying())
            {
                target->SetPaused(true);
                for (const auto& weak : state->previewCopies)
                {
                    if (auto* copy = weak.Get()) copy->SetPaused(true);
                }
            }
        }
    }
}

bool ULiberaEditorConnectionComponent::QueueEditorMessage(const FString& message)
{
    if (!State) return false;
    const auto text = FTCHARToUTF8(*message);
    // No room is no reason to end the connection: the editor asks again.
    if (!State->testsWithoutSocket && !(State->transport && State->transport->HasRoom(text.Length()))) return false;
    return libera_live_preview_send(State->preview, text.Get(), static_cast<uint64>(text.Length())) == LIBERA_OK;
}
