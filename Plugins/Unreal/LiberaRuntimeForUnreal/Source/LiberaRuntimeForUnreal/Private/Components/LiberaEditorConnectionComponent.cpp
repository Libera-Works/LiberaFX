#include "LiberaEditorConnectionComponent.h"

#include "GameFramework/Actor.h"
#include "LiberaEditorConnection.h"
#include "LiberaEffectComponent.h"
#include "LiberaSpawnableAsset.h"
#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"

namespace
{
FMakeLiberaEditorConnection LiberaMakeEditorConnection = nullptr;
const TCHAR* const LiberaDisconnected = TEXT("Disconnected.");
}

void SetLiberaEditorConnectionMaker(FMakeLiberaEditorConnection make)
{
    LiberaMakeEditorConnection = make;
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
    if (!LiberaMakeEditorConnection)
    {
        Status = TEXT("This build has no live preview.");
        static auto told = false;
        if (!told) UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview: %s"), *Status);
        told = true;
        return false;
    }
    if (!Target && GetOwner()) Target = GetOwner()->FindComponentByClass<ULiberaEffectComponent>();
    if (!IsRegistered() || !Target || !Target->IsRegistered())
    {
        Status = TEXT("A registered Libera Effect component is required for .lfxp preview.");
        return false;
    }
    State = LiberaMakeEditorConnection(*this);
    if (!State)
    {
        Status = TEXT("The live preview could not start.");
        return false;
    }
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
    if (!State && Status == LiberaDisconnected) Status = TEXT("Could not connect to the editor.");
    return false;
}

// The connection may end inside each of these calls, so they hold it.
bool ULiberaEditorConnectionComponent::ConnectWithInvitation(const FString& invitation)
{
    if (!LiberaMakeEditorConnection) return BeginConnection(); // says why not
    const auto text = FTCHARToUTF8(*invitation);
    auto parsed = liberafx::host::PreviewConnectionInvitation{};
    auto error = std::string{};
    if (!liberafx::host::parsePreviewConnectionInvitation(text.Get(), static_cast<std::size_t>(text.Length()), parsed, error))
    {
        Status = TEXT("Invalid host, port, access token, or certificate fingerprint.");
        return false;
    }
    if (!BeginConnection()) return false;
    const auto state = State;
    return state->Connect(invitation);
}

bool ULiberaEditorConnectionComponent::FindEditor(const FString& testPipe)
{
    if (!BeginConnection()) return false;
    const auto state = State;
    return state->Find(testPipe);
}

auto ULiberaEditorConnectionComponent::GetFoundEditors() const -> TArray<FFoundEditor>
{
    return State ? State->GetFoundEditors() : TArray<FFoundEditor>{};
}

bool ULiberaEditorConnectionComponent::SelectEditor(const FString& pipeName)
{
    const auto state = State;
    return state && state->Select(pipeName);
}

bool ULiberaEditorConnectionComponent::IsSearching() const { return State && State->IsSearching(); }

#if WITH_DEV_AUTOMATION_TESTS
bool ULiberaEditorConnectionComponent::BeginPreviewForTest()
{
    if (State || !BeginConnection()) return false;
    const auto state = State;
    return state->ConnectForTest();
}

bool ULiberaEditorConnectionComponent::ApplyMessageForTest(TConstArrayView<uint8> message)
{
    const auto state = State;
    return state && state->ApplyMessageForTest(message);
}

int32 ULiberaEditorConnectionComponent::PreviewInstanceCountForTest() const { return State ? State->InstanceCountForTest() : 0; }

ULiberaEffectComponent* ULiberaEditorConnectionComponent::PreviewInstanceForTest(int32 index) const
{
    return State ? State->InstanceForTest(index) : nullptr;
}
#endif

void ULiberaEditorConnectionComponent::CloseConnection(bool restoreEffect)
{
    check(IsInGameThread());
    if (const auto previous = MoveTemp(State))
    {
        previous->End(restoreEffect);
        SetComponentTickEnabled(false);
    }
    bIsConnected = false;
    bEditorPlaying = false;
}

void ULiberaEditorConnectionComponent::DisconnectFromEditor()
{
    CloseConnection(true);
    Status = LiberaDisconnected;
}

void ULiberaEditorConnectionComponent::RequestSnapshot()
{
    check(IsInGameThread());
    if (State) State->RequestPackage();
}

void ULiberaEditorConnectionComponent::TickComponent(float deltaTime, ELevelTick tickType,
    FActorComponentTickFunction* tickFunction)
{
    Super::TickComponent(deltaTime, tickType, tickFunction);
    if (const auto state = State) state->Tick();
}

bool ULiberaEditorConnectionComponent::QueueEditorMessage(const FString& message)
{
    return State && State->QueueMessage(message);
}
