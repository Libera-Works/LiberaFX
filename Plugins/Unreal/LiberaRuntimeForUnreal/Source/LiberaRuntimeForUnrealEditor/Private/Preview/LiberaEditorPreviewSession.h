#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "LiberaPreviewDiscovery.h"
#include "LiberaViewerEndpoint.h"
#include "UObject/StrongObjectPtr.h"

class UWorld;
class AActor;
class FAdvancedPreviewScene;
class FEditorViewportClient;
class SDockTab;
class SEditorViewport;
class SWidget;
struct FLiberaPreviewConnectionInvitation;
class UMaterialInstanceDynamic;
class UCameraComponent;
class ULiberaEffectComponent;
class ULiberaEditorConnectionComponent;

// Isolated editor preview with optional automatic pairing.
class FLiberaEditorPreviewSession final
{
public:
    FLiberaEditorPreviewSession();
    ~FLiberaEditorPreviewSession();
    void Start();
    void Stop();

private:
    friend class FLiberaPreviewDeferredTabTest;
    friend class FLiberaPreviewMenuTest;
    friend class FLiberaPreviewEmptySceneTest;
    friend class FLiberaPreviewProfileRestartTest;
    friend class FLiberaPreviewDiscoveryTest;
    bool Tick(float deltaTime);
    void HandlePostEngineInit();
    TSharedRef<SWidget> BuildPreviewContent();
    TSharedRef<SDockTab> SpawnPreviewTab(const class FSpawnTabArgs& args);
    TSharedPtr<SDockTab> OpenPreviewTab();
    TSharedPtr<SDockTab> FindPreviewTabToReuse(const struct FTabId& id) const;
    void OnPreviewTabClosed(TSharedRef<SDockTab> tab);
    void RegisterPreviewMenu();
    void DiscoverLibera();
    void PollDiscovery();
    void SelectDiscoveredPeer(const FString& pipeName);
    void ConnectFromClipboard();
    bool AcceptConnectionInvitation(const FString& text);
    void ApplyPendingConnection();
    void DisconnectPreview();
    void SavePreviewProfile();

    FTSTicker::FDelegateHandle ticker;
    FDelegateHandle preExit;
    FDelegateHandle postEngineInit;
    FDelegateHandle menuStartup;
    FName tabId = TEXT("LiberaFxPreview");
    FName menuEntryId = TEXT("LiberaFxShowPreview");
    FName menuName = TEXT("LevelEditor.MainMenu.Window");
    TSharedPtr<FAdvancedPreviewScene> previewScene;
    TStrongObjectPtr<UWorld> world;
    TStrongObjectPtr<AActor> previewActor;
    TStrongObjectPtr<ULiberaEffectComponent> effect;
    TStrongObjectPtr<UCameraComponent> previewCamera;
    TStrongObjectPtr<ULiberaEditorConnectionComponent> connection;
    TUniquePtr<FLiberaPreviewConnectionInvitation> pendingConnection;
    TUniquePtr<FLiberaPreviewDiscovery> discovery;
    FLiberaViewerEndpoint viewerEndpoint;
    TArray<FLiberaPreviewDiscoveryCandidate> discoveredPeers;
    FString connectionNotice;
    TSharedPtr<SEditorViewport> viewportWidget;
    TSharedPtr<FEditorViewportClient> viewportClient;
    TWeakPtr<SDockTab> previewTab;
    TSharedPtr<SWidget> previewSettings;
    bool bTabRegistered = false;
    bool bStarted = false;
    bool bOpenRequested = false;
    bool bSettingsVisible = true;
    bool bEngineReady = false;
    bool bPreviewRequested = false;
    bool bTransportRequested = false;
    bool bAutoConnect = false;
    double previewUnitsPerMetre = 100.0;
    int32 previousPreviewProfileIndex = INDEX_NONE;
    FString previousPreviewProfileName;
};
