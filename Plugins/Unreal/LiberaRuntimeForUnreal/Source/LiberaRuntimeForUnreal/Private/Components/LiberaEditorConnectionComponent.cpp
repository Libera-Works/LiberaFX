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
#include "liberafx/engine/Math/LbCoordinateBasis.h"
#include "liberafx/engine/Live/LbLivePreview.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"
#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"

struct FLiberaEditorConnectionState final
{
    FLiberaEditorTransport transport;
    liberafx::livepreview::SequenceCursor sequence;
    liberafx::host::PreviewClockState previewClock;
    TWeakObjectPtr<ULiberaEffectComponent> target;
    double pendingTime = 0;
    bool pendingEvaluation = false;
    bool rejectedSnapshot = false;
    bool awaitingSnapshot = false;
    FString diagnostic;
    TArray<FGuid> watchedIds;
    int64 programSequence = 0;
    int64 lastValueSequence = -1;
    double lastValueTime = 0;
    double nextFeedback = 0;
    // #263: the last "statistics" message sent (sent again only when it changes, at most once a second).
    FString lastStatistics;
    double nextStatistics = 0;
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
    FString lastTransportStatus;
};

namespace {
bool ApplyControl(FLiberaEditorConnectionState& state, const liberafx::livepreview::FrameView& frame)
{
    auto encoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(frame.payload), static_cast<int32>(frame.payloadLength));
    auto reader = TJsonReaderFactory<>::Create(FString(encoded.Length(), encoded.Get()));
    TSharedPtr<FJsonObject> object;
    FString type;
    if (!FJsonSerializer::Deserialize(reader, object) || !object || !object->TryGetStringField(TEXT("type"), type))
    {
        return false;
    }
    if (type == TEXT("preview_motion"))
    {
        const TArray<TSharedPtr<FJsonValue>>* values = nullptr;
        if (object->Values.Num() != 2 || !object->TryGetArrayField(TEXT("matrices"), values) || !values ||
            values->Num() == 0 || values->Num() % 16 != 0 || values->Num() > 16 * 64)
        {
            return false;
        }
        auto instances = TArray<FTransform>{};
        auto* target = state.target.Get();
        for (auto start = 0; start < values->Num(); start += 16)
        {
            double lanes[16] = {};
            for (auto lane = 0; lane < 16; ++lane)
            {
                const auto& value = (*values)[start + lane];
                if (!value || !value->TryGetNumber(lanes[lane]) || !FMath::IsFinite(lanes[lane]) || FMath::Abs(lanes[lane]) > 1000.0)
                {
                    return false;
                }
            }
            if (lanes[12] != 0 || lanes[13] != 0 || lanes[14] != 0 || lanes[15] != 1) return false;
            if (target)
            {
                const auto basis = liberafx::CoordinateBasis{
                    { target->EffectAxes.X, target->EffectAxes.Y, target->EffectAxes.Z },
                    target->HostUnitsPerMetre
                };
                if (liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Transform, true, lanes, 16, lanes) != liberafx::Result::Ok)
                {
                    return false;
                }
            }
            // Effect matrices are row-major column-vector; FMatrix is row-vector.
            auto matrix = FMatrix{};
            for (auto row = 0; row < 4; ++row)
                for (auto column = 0; column < 4; ++column)
                    matrix.M[column][row] = lanes[row * 4 + column];
            instances.Add(FTransform(matrix));
        }
        state.previewInstances = MoveTemp(instances);
        state.previewInstancesDirty = true;
        return true;
    }
    if (type == TEXT("preview_quality"))
    {
        // #109 editor tier preview: -1 returns to Effects Quality.
        double tier = -1;
        if (object->Values.Num() != 2 || !object->TryGetNumberField(TEXT("tier"), tier) || tier != FMath::FloorToDouble(tier) ||
            tier < -1 || tier > 4)
        {
            return false;
        }
        SetLiberaQualityOverride(static_cast<int32>(tier));
        state.qualityOverridden = tier >= 0;
        return true;
    }
    if (type == TEXT("preview_lod_distance"))
    {
        // #146/#185 editor LOD preview: a fixed distance in metres for every view, -1 = Auto (each view's own).
        double distance = -1;
        if (object->Values.Num() != 2 || !object->TryGetNumberField(TEXT("distance"), distance) || !FMath::IsFinite(distance) ||
            (distance < 0 && distance != -1))
        {
            return false;
        }
        LiberaLodViews::SetDistanceOverride(distance);
        state.lodDistanceOverridden = distance >= 0;
        return true;
    }
    if (type != TEXT("watch_values"))
    {
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* ids = nullptr;
    if (!object->TryGetArrayField(TEXT("nodeIds"), ids) || ids->Num() > 64)
    {
        return false;
    }
    auto watched = TArray<FGuid>{};
    for (const auto& value : *ids)
    {
        FString text;
        auto id = FGuid{};
        if (!value->TryGetString(text) || !FGuid::Parse(text, id) || !id.IsValid() || watched.Contains(id))
        {
            return false;
        }
        watched.Add(id);
    }
    state.watchedIds = MoveTemp(watched);
    state.lastValueSequence = -1;
    state.nextFeedback = 0;
    return true;
}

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
        state.pendingEvaluation = state.pendingEvaluation || state.sequence.hasProgram();
        created = true;
    }
    if (created && target->Package == package && target->GetPreviewTime() > 0)
    {
        if (target->Restart() != ELiberaRuntimeResult::Ok) return false;
        state.previewClock = {};
    }
    return true;
}

void SendFeedback(FLiberaEditorConnectionState& state, int64 programSequence)
{
    auto target = state.target.Get();
    if (!target || !state.sequence.hasProgram() || state.watchedIds.IsEmpty())
    {
        return;
    }
    auto now = FPlatformTime::Seconds();
    auto time = target->GetEffectTime();
    if (now < state.nextFeedback && state.lastValueSequence == programSequence && state.lastValueTime == time)
    {
        return;
    }
    state.nextFeedback = now + 0.25;
    auto text = FString{};
    auto writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&text);
    writer->WriteObjectStart();
    writer->WriteValue(TEXT("type"), TEXT("values"));
    writer->WriteValue(TEXT("programSequence"), programSequence);
    writer->WriteValue(TEXT("evaluationTime"), time);
    writer->WriteArrayStart(TEXT("values"));
    auto received = int32{0};
    for (const auto& nodeId : state.watchedIds)
    {
        auto value = FVector4{};
        auto width = int32{};
        if (target->ReadRootValue(nodeId, value, width) != ELiberaRuntimeResult::Ok)
        {
            continue;
        }
        writer->WriteObjectStart();
        writer->WriteValue(TEXT("nodeId"), nodeId.ToString(EGuidFormats::DigitsWithHyphensLower));
        writer->WriteArrayStart(TEXT("components"));
        for (auto index = 0; index < width; ++index)
        {
            writer->WriteValue(value[index]);
        }
        writer->WriteArrayEnd();
        writer->WriteObjectEnd();
        ++received;
    }
    writer->WriteArrayEnd();
    writer->WriteObjectEnd();
    writer->Close();
    if (received != 0 && state.transport.QueueText(text))
    {
        state.lastValueSequence = programSequence;
        state.lastValueTime = time;
    }
}
}

// #263: the counters of the previewed effect and its preview copies, when they changed (once a second at most).
// failed (#445): an error has just stopped that program; its message does not wait.
void SendStatistics(FLiberaEditorConnectionState& state, int64 programSequence, bool failed = false)
{
    auto now = FPlatformTime::Seconds();
    if (!failed && (now < state.nextStatistics || !state.sequence.hasProgram())) return;
    state.nextStatistics = now + 1.0;
    auto effects = TArray<const ULiberaEffectComponent*>{state.target.Get()};
    for (const auto& copy : state.previewCopies) effects.Add(copy.Get());
    auto text = FString{};
    if (!LiberaBuildPreviewStatistics(effects, programSequence, text) || text == state.lastStatistics) return;
    if (failed && !text.Contains(TEXT("\"failure\":"))) return;
    // Nothing to report until a counter is nonzero; afterwards every change, a return to zero included.
    if (state.lastStatistics.IsEmpty() && text.Contains(TEXT("\"counters\":{}")) && !text.Contains(TEXT("\"effects\":")) &&
        !text.Contains(TEXT("\"boxes\":")))
        return;
    if (state.transport.QueueText(text)) state.lastStatistics = MoveTemp(text);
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

auto ULiberaEditorConnectionComponent::ConnectToEditor() -> bool
{
    check(IsInGameThread());
    DisconnectFromEditor();
    if (!IsRegistered() || Port <= 0 || Port > 65535)
    {
        Status = TEXT("Register the component and supply a valid editor port.");
        return false;
    }
    if (!Target && GetOwner())
    {
        Target = GetOwner()->FindComponentByClass<ULiberaEffectComponent>();
    }
    if (!Target || !Target->IsRegistered())
    {
        Status = TEXT("A registered Libera Effect component is required for .lfxp preview.");
        return false;
    }
    auto candidate = MakeShared<FLiberaEditorConnectionState, ESPMode::NotThreadSafe>();
    auto settings = FLiberaEditorTransportSettings{};
    settings.Host = Host;
    settings.Port = static_cast<uint16>(Port);
    settings.AccessToken = AccessToken;
    settings.CertificateFingerprint = CertificateFingerprint;
    settings.PackagePreview = true;
    if (!candidate->transport.Start(settings, Status)) return false;
    candidate->target = Target;
    auto hello = MakeShared<FJsonObject>();
    hello->SetStringField(TEXT("type"), TEXT("hello"));
    hello->SetStringField(TEXT("engine"), TEXT("Unreal"));
    hello->SetStringField(TEXT("role"), TEXT("editor"));
    hello->SetNumberField(TEXT("version"), 1);
    auto capabilities = TArray<TSharedPtr<FJsonValue>>{};
    for (const auto& capability : {TEXT("values"), TEXT("statistics"), TEXT("assets"), TEXT("thumbnails"),
        TEXT("resourceIdentity"), TEXT("unrealPackagePreview")})
    {
        capabilities.Add(MakeShared<FJsonValueString>(capability));
    }
    hello->SetArrayField(TEXT("capabilities"), MoveTemp(capabilities));
    auto viewerName = FString(FApp::GetProjectName());
    if (GetOwner()) viewerName += TEXT(" / ") + GetOwner()->GetName();
    hello->SetStringField(TEXT("viewerName"), viewerName);
    hello->SetStringField(TEXT("viewerId"), ViewerId.ToString(EGuidFormats::DigitsWithHyphensLower));
    hello->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString());
    hello->SetStringField(TEXT("platform"), FPlatformProperties::PlatformName());
    hello->SetStringField(TEXT("renderer"), UTF8_TO_TCHAR(LiberaRendererId(GetWorld()).c_str())); // #391
    auto helloText = FString{};
    auto helloWriter = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&helloText);
    FJsonSerializer::Serialize(hello, helloWriter);
    helloWriter->Close();
    auto helloQueued = candidate->transport.QueueText(
#if WITH_EDITOR
        helloText
#else
        TEXT("{\"type\":\"hello\",\"engine\":\"Unreal\",\"role\":\"runtime\",\"version\":1,\"capabilities\":[\"values\",\"statistics\",\"unrealPackagePreview\"]}")
#endif
    );
    if (!helloQueued)
    {
        candidate->transport.Stop();
        Status = TEXT("The preview transport could not queue its viewer hello.");
        return false;
    }
    OriginalPackage = Target->Package;
    State = MoveTemp(candidate);
    BeginSharedPreview();
    AddTickPrerequisiteComponent(Target);
    LastResult = ELiberaRuntimeResult::NotReady;
    LastAppliedSequence = 0;
    Status = TEXT("Connecting to the editor using certificate-pinned TLS.");
    SetComponentTickEnabled(true);
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
bool ULiberaEditorConnectionComponent::BeginPreviewForTest()
{
    if (!Target && GetOwner()) Target = GetOwner()->FindComponentByClass<ULiberaEffectComponent>();
    if (!Target || !Target->IsRegistered() || State) return false;
    State = MakeShared<FLiberaEditorConnectionState, ESPMode::NotThreadSafe>();
    State->target = Target;
    OriginalPackage = Target->Package;
    BeginSharedPreview();
    return true;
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

// #179: the previewed effect and its copies advance in their world's shared effect world, like game instances, so
// they write and read World Fields together. The editor's isolated preview scene is not a game world; it joins too.
void ULiberaEditorConnectionComponent::BeginSharedPreview()
{
    auto* target = State ? State->target.Get() : nullptr;
    if (!target) return;
    LiberaSharedEffects::EnableSharedWorld(target->GetWorld());
    State->originalSharedSimulation = target->bUseSharedSimulation;
    target->bUseSharedSimulation = true;
}

void ULiberaEditorConnectionComponent::CloseConnection(bool restoreEffect)
{
    check(IsInGameThread());
    auto previous = MoveTemp(State);
    if (previous)
    {
        RestorePreviewInstances(*previous);
        if (auto target = previous->target.Get())
        {
            RemoveTickPrerequisiteComponent(target);
            target->bUseSharedSimulation = previous->originalSharedSimulation;
            if (restoreEffect && PreviewPackage && target->Package == PreviewPackage)
            {
                target->Stop();
                target->SetPackage(OriginalPackage.Get());
            }
        }
        previous->transport.Stop();
        if (previous->qualityOverridden) SetLiberaQualityOverride(-1);
        if (previous->lodDistanceOverridden) LiberaLodViews::SetDistanceOverride(-1);
    }
    PreviewPackage = nullptr;
    OriginalPackage = nullptr;
    bIsConnected = false;
    bEditorPlaying = false;
    SetComponentTickEnabled(false);
}

void ULiberaEditorConnectionComponent::DisconnectFromEditor()
{
    CloseConnection(true);
    Status = TEXT("Disconnected.");
}

void ULiberaEditorConnectionComponent::RequestSnapshot()
{
    check(IsInGameThread());
    if (!State) return;
    State->rejectedSnapshot = false;
    State->awaitingSnapshot = true;
    State->transport.RequestResync();
}

auto ULiberaEditorConnectionComponent::ApplyMessage(TConstArrayView<uint8> message) -> bool
{
    namespace wire = liberafx::livepreview;
    auto state = State;
    if (!state) return false;
    auto frame = wire::FrameView{};
    if (wire::decodeFrame(message.GetData(), message.Num(), frame) != wire::DecodeResult::Ok)
    {
        Status = TEXT("The editor sent an invalid compiled preview frame.");
        return false;
    }
    if (frame.kind == wire::Kind::Control)
    {
        const auto encoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(frame.payload), static_cast<int32>(frame.payloadLength));
        const auto reader = TJsonReaderFactory<>::Create(FString(encoded.Length(), encoded.Get()));
        TSharedPtr<FJsonObject> object;
        FString type;
        FJsonSerializer::Deserialize(reader, object);
        // The JSON reader is forward-only; reuse the object parsed above.
        if (object && object->TryGetStringField(TEXT("type"), type) &&
            type == TEXT("preview_reset") && object->Values.Num() == 1)
        {
            state->pendingEvaluation = false;
            RestorePreviewInstances(*state);
            if (auto target = state->target.Get()) target->Stop();
            return true;
        }
        if (!ApplyControl(*state, frame)) return false;
        if (state->previewInstancesDirty && !SyncPreviewInstances(*state, PreviewPackage, false))
        {
            Status = TEXT("Could not place the preview instances.");
            return false;
        }
        return true;
    }
    if (static_cast<uint16>(frame.kind) == 5)
    {
        if (frame.payloadLength > 1024 * 1024)
        {
            QueueEditorMessage(TEXT("{\"type\":\"asset_result\",\"error\":\"Scene request exceeds the 1 MiB limit.\"}"));
            return true;
        }
        auto utf8 = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(frame.payload), static_cast<int32>(frame.payloadLength));
        auto request = FString(utf8.Length(), utf8.Get());
        auto reader = TJsonReaderFactory<>::Create(request);
        auto object = TSharedPtr<FJsonObject>{};
        auto type = FString{};
        if (!FJsonSerializer::Deserialize(reader, object) || !object || !object->TryGetStringField(TEXT("type"), type))
        {
            QueueEditorMessage(TEXT("{\"type\":\"asset_result\",\"error\":\"Invalid scene request JSON.\"}"));
            return true;
        }
        if (type == TEXT("asset_catalog") || type == TEXT("asset_details") || type == TEXT("asset_thumbnail") || type == TEXT("asset_mesh") ||
            type == TEXT("resource_identity_project") || type == TEXT("resource_identity_probe") ||
            type == TEXT("resource_identity_schema") ||
            type == TEXT("resource_identity_deliver"))
        {
            if (EditorAssetRequestHandler)
            {
                auto response = EditorAssetRequestHandler(request);
                if (!response.IsEmpty()) QueueEditorMessage(response);
            }
            else QueueEditorMessage(TEXT("{\"type\":\"asset_result\",\"error\":\"Unreal asset discovery is unavailable.\"}"));
        }
        else if (type == TEXT("parameter_delta"))
        {
            auto target = state->target.Get();
            if (!target || !target->IsRegistered() || !PreviewPackage || target->Package != PreviewPackage)
            {
                Status = TEXT("Parameter delta requires the active .lfxp preview package.");
                return false;
            }
            auto sequenceResult = state->sequence.validate(frame);
            if (sequenceResult == wire::SequenceResult::Stale)
            {
                return true;
            }
            if (sequenceResult == wire::SequenceResult::Resync)
            {
                if (!state->rejectedSnapshot && !state->awaitingSnapshot) RequestSnapshot();
                return true;
            }
            struct FDeltaOnlyAdapter final : public liberafx::host::IPackagePreviewAdapter
            {
                ULiberaEffectComponent& target;
                const TArray<TWeakObjectPtr<ULiberaEffectComponent>>& copies;
                FDeltaOnlyAdapter(ULiberaEffectComponent& value, const TArray<TWeakObjectPtr<ULiberaEffectComponent>>& others)
                    : target(value), copies(others) {}
                auto loadPackage(const std::uint8_t*, std::size_t, bool, double) -> liberafx::Result override
                {
                    return liberafx::Result::UnsupportedBinary;
                }
                auto setPlayback(bool, double) -> liberafx::Result override
                {
                    return liberafx::Result::UnsupportedBinary;
                }
                auto supportsCurveDeltas() const noexcept -> bool override
                {
                    return true;
                }
                auto applyParameterDelta(const liberafx::host::ParameterDeltaUpdate* updates,
                    std::size_t updateCount) -> liberafx::Result override
                {
                    for (const auto& weak : copies)
                    {
                        if (auto* copy = weak.Get())
                        {
                            const auto result = copy->SetNodeParameters(updates, updateCount);
                            if (result != ELiberaRuntimeResult::Ok) return ToNativeResult(result);
                        }
                    }
                    return ToNativeResult(target.SetNodeParameters(updates, updateCount));
                }
                void resetPreview() override
                {
                    target.Stop();
                }
                auto hasBuiltinSpriteMaterials() const -> bool override
                {
                    return true;
                }
            } adapter(*target, state->previewCopies);
            auto result = liberafx::host::dispatchPackagePreviewFrame(frame, adapter);
            if (result == liberafx::Result::Ok)
            {
                if (state->sequence.commit(frame) != wire::SequenceResult::Accept)
                {
                    RequestSnapshot();
                    return true;
                }
                LastAppliedSequence = static_cast<int64>(FMath::Min(frame.sequence,
                    static_cast<uint64>(MAX_int64)));
                state->diagnostic.Reset();
                LastResult = ELiberaRuntimeResult::Ok;
            }
            else
            {
                state->diagnostic = FString::Printf(TEXT("Runtime rejected parameter_delta (result %d)."),
                    static_cast<int32>(result));
                Status = state->diagnostic;
                LastResult = ToLiberaResult(result);
                RequestSnapshot();
            }
            OnPreviewUpdated.Broadcast(LastResult, LastAppliedSequence);
            return true;
        }
        else if (type == TEXT("reconnect"))
        {
            auto requestId = FString{};
            auto parsedId = FGuid{};
            if (!object->TryGetStringField(TEXT("requestId"), requestId) ||
                !FGuid::ParseExact(requestId, EGuidFormats::DigitsWithHyphens, parsedId) || !parsedId.IsValid())
            {
                QueueEditorMessage(TEXT("{\"type\":\"asset_result\",\"requestId\":\"\",\"operation\":\"reconnect\",\"error\":\"Invalid reconnect request UUID.\"}"));
                return true;
            }
            auto reply = MakeShared<FJsonObject>();
            reply->SetStringField(TEXT("type"), TEXT("asset_result"));
            reply->SetStringField(TEXT("requestId"), requestId);
            reply->SetStringField(TEXT("operation"), TEXT("reconnect"));
            reply->SetField(TEXT("error"), MakeShared<FJsonValueNull>());
            auto response = FString{};
            auto writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&response);
            FJsonSerializer::Serialize(reply, writer);
            writer->Close();
            if (!QueueEditorMessage(response)) return true;
            auto weakThis = TWeakObjectPtr<ULiberaEditorConnectionComponent>(this);
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([weakThis](float)
            {
                if (auto connection = weakThis.Get())
                    connection->ConnectToEditor();
                return false;
            }), 0.1f);
        }
        return true;
    }
    auto sequence = state->sequence.validate(frame);
    if (sequence == wire::SequenceResult::Stale) return true;
    if (sequence == wire::SequenceResult::Resync)
    {
        if (!state->rejectedSnapshot && !state->awaitingSnapshot) RequestSnapshot();
        return true;
    }
    if (frame.kind == wire::Kind::CompileError)
    {
        auto text = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(frame.payload), static_cast<int32>(frame.payloadLength));
        state->diagnostic = FString(text.Length(), text.Get());
        state->sequence.commit(frame);
        state->pendingEvaluation = false;
        Status = TEXT("Editor compilation failed: ") + state->diagnostic;
        LastResult = ELiberaRuntimeResult::UnsupportedBinary;
        OnPreviewUpdated.Broadcast(LastResult, static_cast<int64>(FMath::Min(frame.sequence, static_cast<uint64>(MAX_int64))));
        return true;
    }
    auto target = state->target.Get();
    if (!target || !target->IsRegistered())
    {
        Status = TEXT("The preview target is no longer registered.");
        return false;
    }
    if (frame.kind == wire::Kind::Program)
    {
        if (!PreviewPackage && target->Package != OriginalPackage)
        {
            OriginalPackage = target->Package;
        }
        auto result = ELiberaRuntimeResult::InvalidBinary;
        auto candidate = static_cast<ULiberaSpawnableAsset*>(nullptr);
        if (frame.payloadLength >= 4 && FMemory::Memcmp(frame.payload, "LFXP", 4) == 0)
        {
            candidate = NewObject<ULiberaSpawnableAsset>(this);
            const auto payloadView = TConstArrayView<uint8>(frame.payload,
                static_cast<int32>(frame.payloadLength));
            result = candidate->SetPackageBytes(payloadView);
            if (result == ELiberaRuntimeResult::Ok)
            {
                target->Stop();
                result = target->SetPackage(candidate);
            }
            if (result == ELiberaRuntimeResult::Ok)
            {
                target->TimeScale = frame.playbackRate;
                target->bKeepsPreviewReport = true;
                target->DrawBoxes = MakeShared<FLiberaGpuDrawBoxLog, ESPMode::ThreadSafe>(); // #413: a new program starts with nothing
                result = target->Restart();
                // The editor is told at once what the effect waits for (LastError), instead of a preview that never moves.
                if (target->GetState() == ELiberaEffectState::Loading) result = ELiberaRuntimeResult::NotReady;
            }
        }
        if (result != ELiberaRuntimeResult::Ok)
        {
            state->rejectedSnapshot = true;
            state->awaitingSnapshot = false;
            state->pendingEvaluation = false;
            state->diagnostic = target->LastError.IsEmpty()
                ? TEXT("Runtime rejected the compiled .lfxp effect package.")
                : target->LastError;
            Status = state->diagnostic;
            LastResult = result;
            SendStatistics(*state, static_cast<int64>(FMath::Min(frame.sequence, static_cast<uint64>(MAX_int64))), true);
            OnPreviewUpdated.Broadcast(result, static_cast<int64>(FMath::Min(frame.sequence,
                static_cast<uint64>(MAX_int64))));
            return true;
        }
        PreviewPackage = candidate;
        if (!SyncPreviewInstances(*state, candidate, true))
        {
            Status = TEXT("Could not place the preview instances.");
            return false;
        }
        state->programSequence = static_cast<int64>(FMath::Min(frame.sequence,
            static_cast<uint64>(MAX_int64)));
        state->nextFeedback = 0;
        state->lastValueSequence = -1;
        state->rejectedSnapshot = false;
        state->awaitingSnapshot = false;
        state->sequence.commit(frame);
        state->previewClock = {};
        state->diagnostic.Reset();
        state->pendingTime = frame.timeSeconds;
        state->pendingEvaluation = true;
        bEditorPlaying = (frame.flags & 1u) != 0;
        QueueEditorMessage(FString::Printf(TEXT("{\"type\":\"package_preview_ack\",\"programSequence\":%lld}"),
            state->programSequence));
        LastAppliedSequence = state->programSequence;
        LastResult = ELiberaRuntimeResult::Ok;
        OnPreviewProgramChanged.Broadcast(LastResult, LastAppliedSequence);
        if (State != state) return true;
        OnPreviewUpdated.Broadcast(LastResult, LastAppliedSequence);
        return true;
    }
    if (frame.kind == wire::Kind::Playback && PreviewPackage && target->Package == PreviewPackage)
    {
        if (state->rejectedSnapshot || state->awaitingSnapshot) return true;
        auto requestedPlaying = (frame.flags & 1u) != 0;
        target->TimeScale = frame.playbackRate;
        if (requestedPlaying && (!target->IsPlaying() || target->IsPaused()))
        {
            auto result = target->Play();
            if (result != ELiberaRuntimeResult::Ok)
            {
                LastResult = result;
                Status = target->LastError;
                RequestSnapshot();
                OnPreviewUpdated.Broadcast(result, LastAppliedSequence);
                return true;
            }
        }
        for (const auto& weak : state->previewCopies)
        {
            if (auto* copy = weak.Get())
            {
                copy->TimeScale = frame.playbackRate;
                if (requestedPlaying && (!copy->IsPlaying() || copy->IsPaused())) copy->Play();
            }
        }
        if (state->sequence.commit(frame) != wire::SequenceResult::Accept)
        {
            RequestSnapshot();
            return true;
        }
        state->diagnostic.Reset();
        state->pendingTime = frame.timeSeconds;
        state->pendingEvaluation = true;
        bEditorPlaying = requestedPlaying;
        LastAppliedSequence = static_cast<int64>(FMath::Min(frame.sequence,
            static_cast<uint64>(MAX_int64)));
        LastResult = ELiberaRuntimeResult::Ok;
        OnPreviewUpdated.Broadcast(LastResult, LastAppliedSequence);
        return true;
    }
    Status = TEXT("The editor sent a preview frame unsupported by the .lfxp connection.");
    return false;
}

void ULiberaEditorConnectionComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    auto state = State;
    if (!state) return;
    bIsConnected = state->transport.IsConnected();
    auto message = TArray<uint8>{};
    for (auto index = 0; index < 8 && state->transport.TryReceive(message); ++index)
    {
        if (!ApplyMessage(message))
        {
            auto error = Status;
            CloseConnection(true);
            Status = MoveTemp(error);
            return;
        }
        if (State != state) return;
    }
    SendFeedback(*state, state->programSequence);
    SendStatistics(*state, state->programSequence);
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
            SendStatistics(*state, state->programSequence, true);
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
    Status = state->diagnostic.IsEmpty() ? state->transport.GetStatus() : state->diagnostic;
    auto transportStatus = state->transport.GetStatus();
    if (transportStatus != state->lastTransportStatus)
    {
        state->lastTransportStatus = transportStatus;
        UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview transport: %s"), *transportStatus);
    }
}

bool ULiberaEditorConnectionComponent::QueueEditorMessage(const FString& message)
{
    return State && State->transport.QueueText(message);
}
