#include "LiberaEditorPreviewSession.h"
#include "LiberaEditorPreviewSessionDetail.h"

#include "liberafx/engine/Live/LbPreviewConnectionInvitation.h"

    FLiberaEditorPreviewSession::FLiberaEditorPreviewSession() = default;
FLiberaEditorPreviewSession::~FLiberaEditorPreviewSession() = default;

void FLiberaEditorPreviewSession::Start()
{
    if (bStarted) return;
    bStarted = true;
    auto enabled = FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERA_AUTOMATION_PREVIEW")) == TEXT("1") ||
        FParse::Param(FCommandLine::Get(), TEXT("LiberaPreview"));
    UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview bootstrap: %s."), enabled ? TEXT("enabled") : TEXT("disabled"));
    bTransportRequested = enabled;
    bPreviewRequested = enabled;
    bOpenRequested = enabled;
    bEngineReady = GIsRunning;
    viewerEndpoint.Start(FApp::GetProjectName());
    GConfig->GetBool(kLbPreviewSettingsSection, TEXT("AutoConnect"), bAutoConnect, GEditorPerProjectIni);
    if (bAutoConnect)
    {
        bPreviewRequested = true;
        bOpenRequested = true;
        DiscoverLibera();
    }
    postEngineInit = PostEngineInitDelegate().AddRaw(this, &FLiberaEditorPreviewSession::HandlePostEngineInit);
    preExit = FCoreDelegates::OnPreExit.AddRaw(this, &FLiberaEditorPreviewSession::Stop);
    FGlobalTabmanager::Get()->RegisterNomadTabSpawner(tabId,
        FOnSpawnTab::CreateRaw(this, &FLiberaEditorPreviewSession::SpawnPreviewTab))
        .SetDisplayName(FText::FromString(TEXT("LIBERA FX Preview")))
        .SetAutoGenerateMenuEntry(false)
        .SetMenuType(ETabSpawnerMenuType::Hidden)
        .SetReuseTabMethod(FOnFindTabToReuse::CreateRaw(this, &FLiberaEditorPreviewSession::FindPreviewTabToReuse));
    bTabRegistered = true;
    menuStartup = UToolMenus::RegisterStartupCallback(
        FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FLiberaEditorPreviewSession::RegisterPreviewMenu));
    ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FLiberaEditorPreviewSession::Tick));
}

void FLiberaEditorPreviewSession::RegisterPreviewMenu()
{
    if (!bStarted) return;
    auto owner = FToolMenuOwnerScoped(this);
    auto menu = UToolMenus::Get()->ExtendMenu(menuName);
    auto& section = menu->FindOrAddSection(TEXT("LiberaFxPreview"));
    section.AddMenuEntry(menuEntryId, FText::FromString(TEXT("LIBERA FX Preview")),
        FText::FromString(TEXT("Show the isolated LIBERA FX preview window.")), FSlateIcon(),
        FUIAction(FExecuteAction::CreateLambda([this] { OpenPreviewTab(); })));
}

TSharedPtr<SDockTab> FLiberaEditorPreviewSession::FindPreviewTabToReuse(const FTabId& id) const
{
    (void)id;
    auto tab = previewTab.Pin();
    return tab.IsValid() && tab->GetParentDockTabStack().IsValid() && tab->GetDockArea().IsValid() ? tab : nullptr;
}

TSharedPtr<SDockTab> FLiberaEditorPreviewSession::OpenPreviewTab()
{
    if (!bTabRegistered) return nullptr;
    bPreviewRequested = true;
    bOpenRequested = false;
    auto tab = FGlobalTabmanager::Get()->TryInvokeTab(tabId);
    if (!tab.IsValid()) return nullptr;
    previewTab = tab;
    tab->ActivateInParent(ETabActivationCause::SetDirectly);
    if (auto window = tab->GetParentWindow())
    {
        if (window->IsWindowMinimized()) window->Restore();
        window->ShowWindow();
        if (window != FGlobalTabmanager::Get()->GetRootWindow() && CountDockTabs(window->GetContent()) == 1)
        {
            auto metrics = FDisplayMetrics{};
            FDisplayMetrics::RebuildDisplayMetrics(metrics);
            auto recovered = FVector2f{};
            if (FindVisibleWindowPosition(window->GetPositionInScreen(), window->GetSizeInScreen(), metrics, recovered))
                window->MoveWindowTo(recovered);
        }
        window->BringToFront();
    }
    return tab;
}

void FLiberaEditorPreviewSession::ConnectFromClipboard()
{
    auto text = FString{};
    FPlatformApplicationMisc::ClipboardPaste(text);
    AcceptConnectionInvitation(text);
}

void FLiberaEditorPreviewSession::DiscoverLibera()
{
    pendingInvitation.Reset();
    connectionNotice.Reset();
    bFindRequested = true;
    bPreviewRequested = true;
    ApplyPendingConnection();
}

bool FLiberaEditorPreviewSession::AcceptConnectionInvitation(const FString& text)
{
    check(IsInGameThread());
    const auto utf8 = FTCHARToUTF8(*text);
    auto invitation = liberafx::host::PreviewConnectionInvitation{};
    auto error = std::string{};
    if (!liberafx::host::parsePreviewConnectionInvitation(utf8.Get(), static_cast<std::size_t>(utf8.Length()), invitation, error))
    {
        connectionNotice = UTF8_TO_TCHAR(error.c_str());
        return false;
    }
    pendingInvitation = text;
    bFindRequested = false;
    connectionNotice.Reset();
    bPreviewRequested = true;
    ApplyPendingConnection();
    return true;
}

void FLiberaEditorPreviewSession::ApplyPendingConnection()
{
    if (!bEngineReady || !connection.IsValid()) return;
    if (const auto invitation = MoveTemp(pendingInvitation); !invitation.IsEmpty()) connection->ConnectWithInvitation(invitation);
    else if (bFindRequested)
    {
        auto testPipe = FString{};
        FParse::Value(FCommandLine::Get(), TEXT("LiberaPreviewDiscoveryPipe="), testPipe);
        connection->FindEditor(testPipe);
    }
    pendingInvitation.Reset();
    bFindRequested = false;
}

void FLiberaEditorPreviewSession::DisconnectPreview()
{
    pendingInvitation.Reset();
    bFindRequested = false;
    bTransportRequested = false;
    connectionNotice.Reset();
    if (connection.IsValid())
    {
        connection->DisconnectFromEditor();
        connection->AccessToken.Reset();
        connection->CertificateFingerprint.Reset();
    }
}

void FLiberaEditorPreviewSession::OnPreviewTabClosed(TSharedRef<SDockTab> tab)
{
    if (previewTab.Pin() == tab) previewTab.Reset();
    bOpenRequested = false;
    tab->SetContent(SNullWidget::NullWidget);
}

TSharedRef<SDockTab> FLiberaEditorPreviewSession::SpawnPreviewTab(const FSpawnTabArgs& args)
{
    (void)args;
    if (auto live = FindPreviewTabToReuse(FTabId(tabId))) return live.ToSharedRef();
    bPreviewRequested = true;
    auto tab = SNew(SDockTab).TabRole(ETabRole::NomadTab);
    previewTab = tab;
    tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateRaw(this, &FLiberaEditorPreviewSession::OnPreviewTabClosed));
    tab->SetContent(BuildPreviewContent());
    return tab;
}

void FLiberaEditorPreviewSession::HandlePostEngineInit()
{
    bEngineReady = true;
}

TSharedRef<SWidget> FLiberaEditorPreviewSession::BuildPreviewContent()
{
    if (!previewScene.IsValid() || !viewportWidget.IsValid() || !previewSettings.IsValid())
        return SNew(STextBlock)
            .Text(FText::FromString(TEXT("LIBERA FX Preview will initialize when the editor is ready.")));
    auto makeToggle = [this](const TCHAR* label, FName tag, bool (FAdvancedPreviewScene::*query)() const,
        void (FAdvancedPreviewScene::*toggle)()) -> TSharedRef<SWidget>
    {
        return SNew(SCheckBox)
            .Tag(tag)
            .IsChecked_Lambda([this, query]
            {
                return previewScene.IsValid() && (previewScene.Get()->*query)()
                    ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
            })
            .OnCheckStateChanged_Lambda([this, toggle](ECheckBoxState)
            {
                if (previewScene.IsValid())
                {
                    (previewScene.Get()->*toggle)();
                    SavePreviewProfile();
                }
            })
            [
                SNew(STextBlock).Text(FText::FromString(label))
            ];
    };
    return SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(8, 6)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 16, 0)
                [
                    SNew(SCheckBox)
                    .Tag(FName(TEXT("LiberaFx.Preview.Settings")))
                    .IsChecked_Lambda([this]
                    {
                        return bSettingsVisible ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState state)
                    {
                        bSettingsVisible = state == ECheckBoxState::Checked;
                        SavePreviewProfile();
                    })
                    [
                        SNew(STextBlock).Text(FText::FromString(TEXT("Settings")))
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 16, 0)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this]
                    {
                        return previewScene.IsValid() && viewportClient.IsValid() &&
                            IsPreviewGridEnabled(*previewScene, *viewportClient)
                            ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
                    })
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState)
                    {
                        if (previewScene.IsValid() && viewportClient.IsValid())
                        {
                            TogglePreviewGrid(*previewScene, *viewportClient);
                            SavePreviewProfile();
                        }
                    })
                    [
                        SNew(STextBlock).Text(FText::FromString(TEXT("Grid")))
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 16, 0)
                [
                    makeToggle(TEXT("Floor"), NAME_None, &FAdvancedPreviewScene::IsFloorEnabled,
                        &FAdvancedPreviewScene::HandleToggleFloor)
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 12, 0)
                [
                    makeToggle(TEXT("Environment"), FName(TEXT("LiberaFx.Preview.Environment")), &FAdvancedPreviewScene::IsEnvironmentEnabled,
                        &FAdvancedPreviewScene::HandleToggleEnvironment)
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
                [
                    SNew(STextBlock).Text(FText::FromString(TEXT("Units/m")))
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SSpinBox<double>)
                    .MinDesiredWidth(64.0f)
                    .MinValue(0.01)
                    .MaxValue(10000.0)
                    .Value_Lambda([this] { return previewUnitsPerMetre; })
                    .OnValueCommitted_Lambda([this](double newValue, ETextCommit::Type)
                    {
                        previewUnitsPerMetre = FMath::Clamp(newValue, 0.01, 10000.0);
                        if (effect.IsValid()) effect->HostUnitsPerMetre = previewUnitsPerMetre;
                        SavePreviewProfile();
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(16, 0, 0, 0)
                [
                    SNew(SButton).Text(FText::FromString(TEXT("Connect to Libera")))
                    .ToolTipText(FText::FromString(TEXT("Find a running Libera instance on this PC and connect securely.")))
                    .IsEnabled_Lambda([this] { return !bFindRequested && !(connection.IsValid() && connection->IsSearching()); })
                    .OnClicked_Lambda([this] { DiscoverLibera(); return FReply::Handled(); })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
                [
                    SNew(SCheckBox)
                    .IsChecked_Lambda([this] { return bAutoConnect ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState value)
                    {
                        bAutoConnect = value == ECheckBoxState::Checked;
                        GConfig->SetBool(kLbPreviewSettingsSection, TEXT("AutoConnect"), bAutoConnect, GEditorPerProjectIni);
                        GConfig->Flush(false, GEditorPerProjectIni);
                    })
                    [SNew(STextBlock).Text(FText::FromString(TEXT("Connect on startup")))]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
                [
                    SNew(SComboButton)
                    .Visibility_Lambda([this]
                    {
                        return connection.IsValid() && !connection->GetFoundEditors().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    .OnGetMenuContent_Lambda([this]
                    {
                        auto menu = FMenuBuilder(true, nullptr);
                        const auto found = connection.IsValid() ? connection->GetFoundEditors()
                            : TArray<ULiberaEditorConnectionComponent::FFoundEditor>{};
                        for (const auto& editor : found)
                        {
                            const auto label = editor.ProcessId ? FString::Printf(TEXT("Libera process %u"), editor.ProcessId) : editor.PipeName;
                            menu.AddMenuEntry(FText::FromString(label),
                                FText::FromString(TEXT("Connect to this local Libera instance.")), FSlateIcon(),
                                FUIAction(FExecuteAction::CreateLambda([this, name = editor.PipeName] { if (connection.IsValid()) connection->SelectEditor(name); })));
                        }
                        return menu.MakeWidget();
                    })
                    .ButtonContent()[SNew(STextBlock).Text(FText::FromString(TEXT("Select Libera")))]
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
                [
                    SNew(SButton).Text(FText::FromString(TEXT("Paste Connection")))
                    .ToolTipText(FText::FromString(TEXT("Advanced: copy connection information in Libera Connections, then paste it here.")))
                    .OnClicked_Lambda([this] { ConnectFromClipboard(); return FReply::Handled(); })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
                [
                    SNew(SButton).Text(FText::FromString(TEXT("Disconnect")))
                    .IsEnabled_Lambda([this] { return bFindRequested || !pendingInvitation.IsEmpty() || (connection.IsValid() && connection->IsActive()); })
                    .OnClicked_Lambda([this] { DisconnectPreview(); return FReply::Handled(); })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(16, 0, 0, 0)
                [
                    SNew(SButton)
                    .Text(FText::FromString(TEXT("Frame")))
                    .OnClicked_Lambda([this]
                    {
                        auto bounds = FBox(ForceInit);
                        if (effect.IsValid())
                        {
                            // The measured boxes of the drawn primitives; GPU draws measure the whole world.
                            auto primitives = TArray<FLiberaNativePrimitiveSortInfo>{};
                            effect->GetNativePrimitiveSortInfo(primitives);
                            for (const auto& item : primitives)
                                if (!item.Kind.StartsWith(TEXT("gpu")) && !item.MeasuredBounds.ContainsNaN())
                                    bounds += item.MeasuredBounds.GetBox();
                        }
                        if (viewportClient.IsValid() && bounds.IsValid)
                            viewportClient->FocusViewportOnBox(bounds);
                        return FReply::Handled();
                    })
                ]
                + SHorizontalBox::Slot().FillWidth(1).Padding(16, 0, 0, 0)
                [
                    SNew(STextBlock).Text_Lambda([this]
                    {
                        if (!connectionNotice.IsEmpty()) return FText::FromString(connectionNotice);
                        return FText::FromString(connection.IsValid() && !connection->Status.IsEmpty()
                            ? connection->Status : FString(TEXT("Disconnected — preview only")));
                    })
                ]
            ]
            + SVerticalBox::Slot().FillHeight(1)
            [
                SNew(SSplitter)
                + SSplitter::Slot().Value(0.68f)
                [
                    viewportWidget.ToSharedRef()
                ]
                + SSplitter::Slot().Value(0.32f)
                [
                    SNew(SBox)
                    .Visibility_Lambda([this]
                    {
                        return bSettingsVisible ? EVisibility::Visible : EVisibility::Collapsed;
                    })
                    [
                        previewSettings.ToSharedRef()
                    ]
                ]
            ];
}

void FLiberaEditorPreviewSession::SavePreviewProfile()
{
    if (!previewScene.IsValid()) return;
    if (auto profile = previewScene->GetCurrentProfile())
    {
        GConfig->SetString(kLbPreviewSettingsSection, TEXT("ProfileName"), *profile->ProfileName, GEditorPerProjectIni);
        GConfig->SetBool(kLbPreviewSettingsSection, TEXT("SettingsVisible"), bSettingsVisible, GEditorPerProjectIni);
        GConfig->SetDouble(kLbPreviewSettingsSection, TEXT("HostUnitsPerMetre"), previewUnitsPerMetre, GEditorPerProjectIni);
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
        if (viewportClient.IsValid())
            GConfig->SetBool(kLbPreviewSettingsSection, TEXT("GridVisible"),
                IsPreviewGridEnabled(*previewScene, *viewportClient), GEditorPerProjectIni);
#endif
        GConfig->Flush(false, GEditorPerProjectIni);
        UAssetViewerSettings::Get()->Save();
    }
}

/// The LIBERA FX editor is in front while someone works on an effect. "Use Less CPU when in Background", on by default, would then
/// stop the picture; without a connection or a preview tab Unreal rests as ever.
bool FLiberaEditorPreviewSession::ShowsLiveEffect() const
{
    return connection.IsValid() && connection->bIsConnected && previewTab.IsValid();
}

/// The engine turns real time off in every viewport while it has no focus, again in each frame. A viewport that asks is drawn nevertheless.
void FLiberaEditorPreviewSession::DrawInBackground()
{
    if (!viewportClient.IsValid() || viewportClient->IsRealtime() || !ShowsLiveEffect()) return;
    auto wanted = false; // false: the user turned Realtime off for this viewport
    viewportClient->SaveRealtimeStateToConfig(wanted);
    if (wanted) viewportClient->Invalidate(false, false);
}

bool FLiberaEditorPreviewSession::Tick(float deltaTime)
{
    viewerEndpoint.SetConnected(connection.IsValid() && connection->bIsConnected);
    auto incomingInvitation = FString{};
    if (viewerEndpoint.TakeInvitation(incomingInvitation) && AcceptConnectionInvitation(incomingInvitation))
        bOpenRequested = true;
    if (!bEngineReady || !bPreviewRequested) return true;
    if (!world.IsValid())
    {
        if (!GEngine) return true;
        UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview: creating isolated scene."));
        auto userSettings = GetMutableDefault<UEditorPerProjectUserSettings>();
        previousPreviewProfileIndex = userSettings->AssetViewerProfileIndex;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
        previousPreviewProfileName = userSettings->AssetViewerProfileName;
#endif
        auto construction = FPreviewScene::ConstructionValues{};
        construction.SetTransactional(false).SetCreatePhysicsScene(false).AllowAudioPlayback(false);
        previewScene = MakeShared<FAdvancedPreviewScene>(construction);
        auto settings = UAssetViewerSettings::Get();
        auto profileName = FString(TEXT("LIBERA FX"));
        GConfig->GetBool(kLbPreviewSettingsSection, TEXT("SettingsVisible"), bSettingsVisible, GEditorPerProjectIni);
        auto profileIndex = settings->Profiles.IndexOfByPredicate([&profileName](const FPreviewSceneProfile& profile)
        {
            return profile.ProfileName == profileName;
        });
        if (profileIndex == INDEX_NONE)
        {
            auto profile = FPreviewSceneProfile{};
            profile.ProfileName = TEXT("LIBERA FX");
            profile.bSharedProfile = false;
            profile.bIsEngineDefaultProfile = false;
            profileIndex = settings->Profiles.Add(profile);
            settings->PostEditChange();
            settings->Save();
        }
        previewScene->SetProfileIndex(profileIndex);
        userSettings->AssetViewerProfileIndex = profileIndex;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
        userSettings->AssetViewerProfileName = profileName;
#endif
        world.Reset(previewScene->GetWorld());
        if (!world.IsValid())
        {
            UE_LOG(LogTemp, Error, TEXT("LIBERA FX preview: isolated world creation failed."));
            Stop();
            return false;
        }
        auto parameters = FActorSpawnParameters{};
        parameters.ObjectFlags = RF_Transient;
        parameters.Name = FName(TEXT("LiberaFxPreview"));
        auto actor = world->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, parameters);
        if (!actor) { Stop(); return false; }
        previewActor.Reset(actor);
        // Without a Controller an effect does not change the screen (#526).
        auto controllerParameters = FActorSpawnParameters{};
        controllerParameters.ObjectFlags = RF_Transient;
        world->SpawnActor<ALiberaPostProcessController>(controllerParameters);

        auto rootComponent = NewObject<USceneComponent>(actor, NAME_None, RF_Transient);
        actor->SetRootComponent(rootComponent);
        actor->AddInstanceComponent(rootComponent);
        rootComponent->RegisterComponent();
        GConfig->GetDouble(kLbPreviewSettingsSection, TEXT("HostUnitsPerMetre"), previewUnitsPerMetre, GEditorPerProjectIni);
        previewUnitsPerMetre = FMath::Clamp(previewUnitsPerMetre, 0.01, 10000.0);
        effect.Reset(NewObject<ULiberaEffectComponent>(actor));
        effect->bAutoPlay = false;
        actor->AddInstanceComponent(effect.Get());
        effect->RegisterComponent();
        effect->HostUnitsPerMetre = previewUnitsPerMetre;
        effect->AssetBindings.Add({TEXT("builtin:unlit-color"), CreatePreviewColorMaterial()});
        previewCamera.Reset(NewObject<UCameraComponent>(actor, NAME_None, RF_Transient));
        previewCamera->SetupAttachment(rootComponent);
#if WITH_EDITORONLY_DATA
        // The effect's camera only supplies a view; hide the editor's camera mesh and frustum lines.
        previewCamera->SetCameraMesh(nullptr);
        previewCamera->bDrawFrustumAllowed = false;
#endif
        actor->AddInstanceComponent(previewCamera.Get());
        previewCamera->RegisterComponent();
        effect->EffectCameraOverride = previewCamera.Get();
        connection.Reset(NewObject<ULiberaEditorConnectionComponent>(actor));
        connection->Target = effect.Get();
        connection->Host = TEXT("127.0.0.1");
        auto port = int32{8766};
        auto portText = FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERA_PREVIEW_PORT"));
        if (!portText.IsEmpty()) LexTryParseString(port, *portText);
        connection->Port = port;
        connection->AccessToken = FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERA_PREVIEW_TOKEN"));
        connection->CertificateFingerprint = FPlatformMisc::GetEnvironmentVariable(TEXT("LIBERA_PREVIEW_FINGERPRINT"));
        UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview: endpoint port %d, credential fields %s."),
            port, !connection->AccessToken.IsEmpty() && !connection->CertificateFingerprint.IsEmpty()
                ? TEXT("present") : TEXT("missing"));
        pictures = MakeUnique<FLiberaPreviewPictures>([this](const FString& message) { return connection->QueueEditorMessage(message); });
        connection->EditorAssetRequestHandler = [this](const FString& request)
        {
            return pictures->Take(request) ? FString{} : FLiberaEditorAssetAdapter::ProcessRequest(request);
        };
        actor->AddInstanceComponent(connection.Get());
        connection->RegisterComponent();
        if (!pendingInvitation.IsEmpty() || bFindRequested)
            ApplyPendingConnection();
        else if (bTransportRequested && !connection->ConnectToEditor())
        {
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX preview could not connect: %s"), *connection->Status);
        }
        else if (bTransportRequested)
            UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview: connecting."));
        viewportWidget = SNew(SLiberaPreviewViewport, previewScene.ToSharedRef(), actor);
        viewportClient = viewportWidget->GetViewportClient();
        if (auto* floor = const_cast<UStaticMeshComponent*>(previewScene->GetFloorMeshComponent()))
            floor->SetWorldScale3D(FVector(25.0f, 25.0f, 1.0f));
#if UE_VERSION_OLDER_THAN(5, 8, 0)
        viewportClient->EngineShowFlags.SetGrid(previewScene->IsGridEnabled());
#else
        auto gridVisible = viewportClient->IsSetShowGridChecked();
        GConfig->GetBool(kLbPreviewSettingsSection, TEXT("GridVisible"), gridVisible, GEditorPerProjectIni);
        viewportClient->EngineShowFlags.SetGrid(gridVisible);
#endif
        auto& previewModule = FModuleManager::LoadModuleChecked<FAdvancedPreviewSceneModule>(TEXT("AdvancedPreviewScene"));
        previewSettings = previewModule.CreateAdvancedPreviewSceneSettingsWidget(previewScene.ToSharedRef());
        if (GEditor)
            fullSpeed = GEditor->ShouldDisableCPUThrottlingDelegates.Add_GetRef(UEditorEngine::FShouldDisableCPUThrottling::CreateRaw(
                this, &FLiberaEditorPreviewSession::ShowsLiveEffect)).GetHandle();
        if (auto tab = previewTab.Pin())
            tab->SetContent(BuildPreviewContent());
        else if (bOpenRequested)
            OpenPreviewTab();
    }
    if (viewportClient.IsValid() && previewScene.IsValid())
        if (auto profile = previewScene->GetCurrentProfile())
            profile->SetShowFlags(viewportClient->EngineShowFlags);
    if (viewportClient.IsValid() && previewCamera.IsValid())
        previewCamera->SetWorldLocationAndRotation(viewportClient->GetViewLocation(), viewportClient->GetViewRotation());
    if (effect->IsComponentTickEnabled())
        effect->TickComponent(deltaTime, LEVELTICK_All, &effect->PrimaryComponentTick);
    connection->TickComponent(deltaTime, LEVELTICK_All, &connection->PrimaryComponentTick);
    if (connection->bIsConnected) pictures->Tick();
    else pictures->End();
    DrawInBackground();
    return true;
}

void FLiberaEditorPreviewSession::Stop()
{
    viewerEndpoint.Stop();
    bStarted = false;
    if (GEditor && fullSpeed.IsValid())
        GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll([this](const auto& item) { return item.GetHandle() == fullSpeed; });
    fullSpeed.Reset();
    if (menuStartup.IsValid()) UToolMenus::UnRegisterStartupCallback(menuStartup);
    menuStartup.Reset();
    UToolMenus::UnregisterOwner(this);
    if (preExit.IsValid()) FCoreDelegates::OnPreExit.Remove(preExit);
    preExit.Reset();
    if (postEngineInit.IsValid()) PostEngineInitDelegate().Remove(postEngineInit);
    postEngineInit.Reset();
    bPreviewRequested = false;
    bTransportRequested = false;
    bOpenRequested = false;
    pendingInvitation.Reset();
    bFindRequested = false;
    connectionNotice.Reset();
    if (ticker.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(ticker);
    ticker.Reset();
    SavePreviewProfile();
    if (auto tab = previewTab.Pin())
    {
        tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback());
        tab->SetContent(SNullWidget::NullWidget);
        tab->RequestCloseTab();
    }
    previewTab.Reset();
    previewSettings.Reset();
    if (previousPreviewProfileIndex != INDEX_NONE)
    {
        auto userSettings = GetMutableDefault<UEditorPerProjectUserSettings>();
        userSettings->AssetViewerProfileIndex = previousPreviewProfileIndex;
#if UE_VERSION_OLDER_THAN(5, 8, 0)
        userSettings->AssetViewerProfileName = previousPreviewProfileName;
#endif
        previousPreviewProfileIndex = INDEX_NONE;
        previousPreviewProfileName.Reset();
    }
    if (bTabRegistered)
    {
        FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(tabId);
        bTabRegistered = false;
    }
    viewportClient.Reset();
    viewportWidget.Reset();
    pictures.Reset();
    if (connection.IsValid())
    {
        connection->EditorAssetRequestHandler = {};
        connection->DisconnectFromEditor();
        connection->UnregisterComponent();
    }
    if (effect.IsValid())
    {
        effect->Stop();
        effect->UnregisterComponent();
    }
    if (previewActor.IsValid()) previewActor->Destroy();
    connection.Reset();
    effect.Reset();
    previewCamera.Reset();
    previewActor.Reset();
    world.Reset();
    previewScene.Reset();
}
