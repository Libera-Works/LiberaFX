#pragma once

#include "LiberaEditorConnection.h"
#include "LiberaEditorConnectionStatistics.h"
#include "LiberaEditorTransport.h"
#include "LiberaEffectComponent.h"
#include "liberafx/LivePreview.h"
#include "liberafx/engine/Live/LbPackagePreviewContract.h"

/// One connection: the live preview library (liberafx/LivePreview.h) finds the editor, checks it, connects and reads its messages.
/// Here is what it asks of Unreal.
struct FLiberaEditorConnectionState final : ILiberaEditorConnection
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

    liberafx::host::PreviewClock previewClock; // the editor's times, and when the effect steps to them
    TWeakObjectPtr<ULiberaEffectComponent> target;
    bool stopped = false; // with an error, which the editor knows: its next time starts the effect again
    double originalTimeScale = 1;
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
    bool lodDistanceOverridden = false;

    explicit FLiberaEditorConnectionState(ULiberaEditorConnectionComponent& owner) : component(owner), target(owner.Target) {}
    ~FLiberaEditorConnectionState() override;
    bool Create();
    LiberaLivePreviewStatus GetStatus() const;
    int64 GetSequence() const;
    bool HasPackage() const { return component.PreviewPackage != nullptr; }
    LIBERALIVEPREVIEW_API void Update();
    LIBERALIVEPREVIEW_API bool ShowStatus();
    TArray<ULiberaEffectComponent*, TInlineAllocator<8>> Instances() const; // the target and its copies
    ELiberaRuntimeResult Follow(); // steps them toward the editor's time
    ELiberaRuntimeResult RestartAll();

    bool Connect(const FString& invitation) override;
    bool Find(const FString& testPipe) override;
    auto GetFoundEditors() const -> TArray<ULiberaEditorConnectionComponent::FFoundEditor> override;
    bool Select(const FString& pipeName) override;
    bool IsSearching() const override { return GetStatus().state == LIBERA_LIVE_PREVIEW_SEARCHING; }
    void RequestPackage() override { libera_live_preview_request_package(preview); }
    void Tick() override;
    bool QueueMessage(const FString& message) override;
    void End(bool restoreEffect) override;
    // Without a socket (testsWithoutSocket): a message of the editor.
    LIBERALIVEPREVIEW_API bool ReceiveWithoutSocket(TConstArrayView<uint8> message);

    // The callbacks of the library.
    LiberaResult Open(uint64 socket, const char* host, uint32 port, const char* path);
    void Close(uint64 socket);
    LiberaResult AcceptPackage(TConstArrayView<uint8> bytes, bool playing, double time);
    LiberaResult SetPlayback(bool playing, double time);
    LiberaResult ApplyParameters(const char* json, uint64 length);
    LiberaResult SetInstances(const double* matrices, uint32 count);
    void Reset();
    void BeginEffect();
    void EndEffect(bool restorePackage);
    void CompileError(const FString& text);
    void ReadValues(const uint8* ids, uint32 count, double& time, LiberaLivePreviewValue* values);
    void AnswerRequest(const char* json, uint64 length);
};
