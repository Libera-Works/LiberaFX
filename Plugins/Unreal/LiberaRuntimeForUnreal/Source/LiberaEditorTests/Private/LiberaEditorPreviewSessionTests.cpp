#include "../Preview/LiberaEditorPreviewSessionDetail.h"
#include "LiberaTestSkip.h"
#include "Render/LiberaPostProcess.h"
#include "Misc/FileHelper.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewDeferredTabTest, "Libera.Editor.Preview.DeferredTabRestoration",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewDeferredTabTest::RunTest(const FString&)
{
    auto session = FLiberaEditorPreviewSession{};
    auto args = FSpawnTabArgs(TSharedPtr<SWindow>{}, FTabId(kLbPreviewTabId));
    auto tab = session.SpawnPreviewTab(args);
    TestEqual(TEXT("Early layout restoration creates a placeholder without dereferencing scene resources"),
        tab->GetContent()->GetType(), FName(TEXT("STextBlock")));
    TestTrue(TEXT("A pre-initialization ticker remains registered"), session.Tick(0));
    TestFalse(TEXT("Restoration does not create a world before engine initialization"), session.world.IsValid());
    session.Stop();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewMenuTest, "Libera.Editor.Preview.MenuShowLifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewMenuTest::RunTest(const FString&)
{
    if (!FSlateApplication::IsInitialized())
    {
        AddError(TEXT("Native preview menu tests require an initialized Slate application."));
        return false;
    }
    auto manager = FGlobalTabmanager::Get();
    auto hadProductionSpawner = manager->HasTabSpawner(kLbPreviewTabId);
    auto session = FLiberaEditorPreviewSession{};
    session.tabId = TEXT("LiberaFxPreviewLifecycleTest");
    session.menuEntryId = TEXT("LiberaFxPreviewLifecycleTestShow");
    session.menuName = TEXT("LiberaFxPreviewLifecycleTest.Window");
    session.Start();
    session.Start();
    session.bEngineReady = false;
    session.bTransportRequested = false;
    session.bOpenRequested = false;
    session.RegisterPreviewMenu();
    session.RegisterPreviewMenu();
    auto menu = UToolMenus::Get()->FindMenu(session.menuName);
    if (!TestNotNull(TEXT("Owned preview menu is registered"), menu)) { session.Stop(); return false; }
    auto entries = 0;
    for (const auto& section : menu->Sections)
        for (const auto& entry : section.Blocks)
            if (entry.Name == session.menuEntryId) ++entries;
    TestEqual(TEXT("Repeated startup/menu registration produces one owned Show entry"), entries, 1);
    auto first = session.OpenPreviewTab();
    if (!TestTrue(TEXT("Show attaches an actual preview tab"), first.IsValid() && first->GetParentWindow().IsValid()))
    { session.Stop(); return false; }
    auto second = session.OpenPreviewTab();
    TestTrue(TEXT("Repeated Show reuses the same attached tab"), second == first);
    auto window = first->GetParentWindow();
    if (window != manager->GetRootWindow())
    {
        window->HideWindow();
        session.OpenPreviewTab();
        TestTrue(TEXT("Show recovers a hidden floating preview window"), window->IsVisible());
        if (CountDockTabs(window->GetContent()) == 1)
        {
            window->MoveWindowTo(FVector2f(1000000.f, 1000000.f));
            session.OpenPreviewTab();
            auto displays = FDisplayMetrics{};
            FDisplayMetrics::RebuildDisplayMetrics(displays);
            auto unused = FVector2f{};
            TestFalse(TEXT("Show brings a fully offscreen dedicated preview back to a work area"),
                FindVisibleWindowPosition(window->GetPositionInScreen(), window->GetSizeInScreen(), displays, unused));
        }
    }
    first->RequestCloseTab();
    session.Tick(0);
    TestFalse(TEXT("Intentional close does not reopen on the next ticker"), session.previewTab.IsValid());
    auto fresh = session.OpenPreviewTab();
    TestTrue(TEXT("Show after close creates a fresh attached tab, not a retained ghost"),
        fresh.IsValid() && fresh != first && fresh->GetParentWindow().IsValid() && fresh->GetParentWindow()->IsVisible());
    session.Stop();
    TestTrue(TEXT("Stopping the fixture preserves the production spawner"),
        manager->HasTabSpawner(kLbPreviewTabId) == hadProductionSpawner);
    auto hasOwnedEntry = false;
    for (const auto& section : menu->Sections)
        hasOwnedEntry |= section.FindEntry(session.menuEntryId) != nullptr;
    TestFalse(TEXT("Stopping unregisters only the fixture's owned menu entry"), hasOwnedEntry);

    auto displays = FDisplayMetrics{};
    displays.PrimaryDisplayWorkAreaRect = FPlatformRect{0, 0, 1920, 1080};
    auto leftMonitor = FMonitorInfo{};
    leftMonitor.WorkArea = FPlatformRect{-1920, 0, 0, 1080};
    displays.MonitorInfo.Add(leftMonitor);
    auto rightMonitor = FMonitorInfo{};
    rightMonitor.WorkArea = displays.PrimaryDisplayWorkAreaRect;
    displays.MonitorInfo.Add(rightMonitor);
    auto recovered = FVector2f{};
    TestFalse(TEXT("Preview on a secondary display is not repositioned"),
        FindVisibleWindowPosition(FVector2f(-1000, 100), FVector2f(600, 400), displays, recovered));
    TestFalse(TEXT("Partly visible preview windows retain their position"),
        FindVisibleWindowPosition(FVector2f(1900, 100), FVector2f(600, 400), displays, recovered));
    TestTrue(TEXT("Fully offscreen preview recovery selects a visible work area"),
        FindVisibleWindowPosition(FVector2f(4000, 100), FVector2f(600, 400), displays, recovered));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewEmptySceneTest, "Libera.Editor.Preview.EmptySceneAndDeferredConnection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewEmptySceneTest::RunTest(const FString&)
{
    auto session = FLiberaEditorPreviewSession{};
    auto invitation = FString(TEXT("{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\","
        "\"port\":8766,\"accessToken\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\","
        "\"certificateFingerprint\":\"abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789\"}"));
    TestTrue(TEXT("Validated connection can be queued before scene/engine readiness"),
        session.AcceptConnectionInvitation(invitation));
    session.Tick(0);
    TestFalse(TEXT("Pending manual connection does not create a world before engine readiness"), session.world.IsValid());
    TestTrue(TEXT("Malformed clipboard text leaves the last validated pending invitation intact"),
        !session.AcceptConnectionInvitation(TEXT("{}")) && session.pendingInvitation == invitation);
    session.DisconnectPreview();
    session.bEngineReady = true;
    session.bPreviewRequested = true;
    TestTrue(TEXT("An empty isolated preview initializes without a transport"), session.Tick(0));
    if (!TestTrue(TEXT("Empty preview actor exists"), session.previewActor.IsValid())) { session.Stop(); return false; }
    const auto* screen = session.world->GetSubsystem<ULiberaPostProcessSubsystem>();
    TestTrue(TEXT("The preview has a Post Process Controller, so an effect can change its screen"), screen && screen->GetController());
    auto gridWasEnabled = IsPreviewGridEnabled(*session.previewScene, *session.viewportClient);
    TogglePreviewGrid(*session.previewScene, *session.viewportClient);
    session.Tick(0);
    TestEqual(TEXT("Grid toggle survives preview profile application"),
        IsPreviewGridEnabled(*session.previewScene, *session.viewportClient), !gridWasEnabled);
    session.SavePreviewProfile();
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
    auto savedGridVisible = gridWasEnabled;
    TestTrue(TEXT("Viewport-owned grid visibility is persisted"),
        GConfig->GetBool(kLbPreviewSettingsSection, TEXT("GridVisible"), savedGridVisible, GEditorPerProjectIni));
    TestEqual(TEXT("Saved grid visibility matches the viewport"), savedGridVisible, !gridWasEnabled);
#endif
    TogglePreviewGrid(*session.previewScene, *session.viewportClient);
    session.SavePreviewProfile();
    auto meshes = TArray<UStaticMeshComponent*>{};
    session.previewActor->GetComponents(meshes);
    // UE still adds an (empty) camera proxy component; it must not show a camera mesh.
    TestFalse(TEXT("The preview camera shows no camera mesh"), meshes.ContainsByPredicate(
        [](const UStaticMeshComponent* mesh) { return mesh->IsVisualizationComponent() && mesh->GetStaticMesh(); }));
    meshes.RemoveAll([](const UStaticMeshComponent* mesh) { return mesh->IsVisualizationComponent(); });
    TestEqual(TEXT("Empty preview contains no static mesh placeholder"), meshes.Num(), 0);
    auto camera = session.viewportClient->GetViewLocation();
    auto frameKey = FKeyEvent(EKeys::F, FModifierKeysState{}, uint32{0}, false, uint32{0}, uint32{0});
    session.viewportWidget->OnKeyDown(FGeometry{}, frameKey);
    TestTrue(TEXT("Framing an empty scene does not fabricate bounds or move the camera"),
        session.viewportClient->GetViewLocation().Equals(camera));
    session.viewportClient->SetViewLocation(FVector(123, 456, 789));
    auto args = FSpawnTabArgs(TSharedPtr<SWindow>{}, FTabId(kLbPreviewTabId));
    auto closedTab = session.SpawnPreviewTab(args);
    closedTab->RequestCloseTab();
    auto reopenedTab = session.SpawnPreviewTab(args);
    TestTrue(TEXT("Closing and recreating preview content preserves the existing camera"),
        reopenedTab != closedTab && session.viewportClient->GetViewLocation().Equals(FVector(123, 456, 789)));
    session.Stop();
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewBackgroundTest, "Libera.Editor.Preview.MovesInBackground",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// With the LIBERA FX editor in front Unreal has no focus: it slows down and turns real time off in every viewport.
bool FLiberaPreviewBackgroundTest::RunTest(const FString&)
{
    auto& throttling = GEditor->ShouldDisableCPUThrottlingDelegates;
    const auto before = throttling.Num();
    auto session = FLiberaEditorPreviewSession{};
    session.tabId = TEXT("LiberaFxPreviewBackgroundTest");
    session.bEngineReady = true;
    session.bPreviewRequested = true;
    if (!TestTrue(TEXT("The preview scene is there"), session.Tick(0) && session.viewportClient.IsValid()) ||
        !TestEqual(TEXT("One answer about the engine's speed is registered"), throttling.Num(), before + 1))
    {
        session.Stop();
        return false;
    }
    const auto override = FText::FromString(TEXT("Background Process"));
    session.viewportClient->AddRealtimeOverride(false, override);
    const auto expect = [&](const TCHAR* state, bool moves)
    {
        TestEqual(FString::Printf(TEXT("%s: the engine keeps its speed"), state), throttling.Last().Execute(), moves);
        session.viewportClient->bNeedsRedraw = false;
        session.DrawInBackground();
        TestEqual(FString::Printf(TEXT("%s: the preview asks to be drawn"), state), session.viewportClient->bNeedsRedraw, moves);
    };
    auto tab = session.SpawnPreviewTab(FSpawnTabArgs(TSharedPtr<SWindow>{}, FTabId(session.tabId)));
    expect(TEXT("Not connected"), false);
    session.connection->bIsConnected = true;
    expect(TEXT("Connected"), true);
    session.viewportClient->SetRealtime(false);
    session.viewportClient->bNeedsRedraw = false;
    session.DrawInBackground();
    TestFalse(TEXT("Realtime turned off by the user stays off"), session.viewportClient->bNeedsRedraw);
    session.viewportClient->SetRealtime(true);
    tab->RequestCloseTab();
    expect(TEXT("Tab closed"), false);
    session.viewportClient->RemoveRealtimeOverride(override);
    session.connection->bIsConnected = false;
    session.Stop();
    TestEqual(TEXT("Nothing of the preview stays registered"), throttling.Num(), before);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewProfileRestartTest, "Libera.Editor.Preview.ProfileRestart",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewProfileRestartTest::RunTest(const FString&)
{
    auto fixture = FString{};
    auto phase = FString{};
    // Both steps of the two-step pass: the editor runs with -UserDir=<work root>/user, so its config is the fixture's.
    if (!FParse::Value(FCommandLine::Get(), TEXT("LiberaTwoStepWorkRoot="), fixture) ||
        !FParse::Value(FCommandLine::Get(), TEXT("LiberaTwoStep="), phase))
    {
        return LiberaTestSkip::TwoStep(*this, TEXT("write+read"));
    }
    fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(fixture, TEXT("user")));
    phase = phase == TEXT("write") ? TEXT("Write") : phase == TEXT("read") ? TEXT("Read") : phase;
    if (!TestTrue(TEXT("Both active config paths belong to the isolated fixture"),
            !FPaths::IsRelative(fixture) &&
            FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(GEditorIni), fixture) &&
            FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(GEditorPerProjectIni), fixture)))
    {
        return false;
    }
    auto marker = FPaths::Combine(fixture, TEXT("profile-written.txt"));
    auto writing = phase == TEXT("Write");
    if (!TestTrue(TEXT("Write must use a fresh fixture; Read must use the completed Write fixture"),
            (writing || phase == TEXT("Read")) && IFileManager::Get().FileExists(*marker) != writing))
    {
        return false;
    }

    auto settings = GetMutableDefault<UEditorPerProjectUserSettings>();
    const auto& profiles = UAssetViewerSettings::Get()->Profiles;
    auto originalProfile = profiles.IndexOfByPredicate([](const FPreviewSceneProfile& profile)
    {
        return profile.ProfileName != TEXT("LIBERA FX");
    });
    if (!TestTrue(TEXT("A separate stock profile is available for the restore check"), profiles.IsValidIndex(originalProfile)))
    {
        return false;
    }
    auto restoreIndex = TGuardValue<int32>(settings->AssetViewerProfileIndex, originalProfile);
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    auto originalName = profiles[originalProfile].ProfileName;
    auto restoreName = TGuardValue<FString>(settings->AssetViewerProfileName, originalName);
#endif
    auto session = FLiberaEditorPreviewSession{};
    session.bEngineReady = true;
    session.bPreviewRequested = true;
    if (!TestTrue(TEXT("Create an isolated preview scene"), session.Tick(0) && session.previewScene.IsValid()))
    {
        session.Stop();
        return false;
    }
    auto content = session.BuildPreviewContent();
    auto findCheckBox = [](auto&& self, const TSharedRef<SWidget>& widget, FName tag) -> TSharedPtr<SCheckBox>
    {
        if (widget->GetTag() == tag)
        {
            return StaticCastSharedRef<SCheckBox>(widget);
        }
        auto children = widget->GetChildren();
        for (auto index = 0; index < children->Num(); ++index)
        {
            if (auto match = self(self, children->GetChildAt(index), tag))
            {
                return match;
            }
        }
        return nullptr;
    };
    auto environment = findCheckBox(findCheckBox, content, FName(TEXT("LiberaFx.Preview.Environment")));
    auto panel = findCheckBox(findCheckBox, content, FName(TEXT("LiberaFx.Preview.Settings")));
    if (!TestTrue(TEXT("Find the production Environment and Settings checkboxes"), environment.IsValid() && panel.IsValid()))
    {
        session.Stop();
        return false;
    }
    auto profile = session.previewScene->GetCurrentProfile();
    TestTrue(TEXT("The preview uses its dedicated LIBERA FX profile"),
        profile && profile->ProfileName == TEXT("LIBERA FX"));
    if (writing)
    {
        if (!TestTrue(TEXT("The fresh fixture starts with both controls checked"), environment->IsChecked() && panel->IsChecked()))
        {
            session.Stop();
            return false;
        }
        auto activate = [](SCheckBox& control)
        {
            auto input = FKeyEvent(EKeys::SpaceBar, FModifierKeysState{}, uint32{0}, false, uint32{0}, uint32{0});
            return control.OnKeyDown(FGeometry{}, input).IsEventHandled() &&
                control.OnKeyUp(FGeometry{}, input).IsEventHandled();
        };
        TestTrue(TEXT("Keyboard activation is handled by the Environment checkbox"), activate(*environment));
        TestTrue(TEXT("Keyboard activation is handled by the Settings checkbox"), activate(*panel));
    }
    TestFalse(TEXT("Environment control is unchecked"), environment->IsChecked());
    TestFalse(TEXT("Environment is disabled in the preview scene"), session.previewScene->IsEnvironmentEnabled());
    profile = session.previewScene->GetCurrentProfile();
    TestTrue(TEXT("The dedicated profile records the Environment change"), profile && !profile->bShowEnvironment);
    TestFalse(TEXT("Settings control is unchecked"), panel->IsChecked());
    TestFalse(TEXT("The settings panel visibility is disabled"), session.bSettingsVisible);
    content = SNullWidget::NullWidget;
    environment.Reset();
    panel.Reset();
    session.Stop();
    TestEqual(TEXT("Stopping the preview restores the editor's prior profile index"),
        settings->AssetViewerProfileIndex, originalProfile);
#if UE_VERSION_OLDER_THAN(5, 8, 0)
    TestEqual(TEXT("Stopping the preview restores the editor's prior profile name"),
        settings->AssetViewerProfileName, originalName);
#endif
    if (writing && !HasAnyErrors())
    {
        TestTrue(TEXT("Write the completed-phase marker"), FFileHelper::SaveStringToFile(TEXT("Written"), *marker));
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaPreviewCameraTest, "Libera.Editor.Preview.NativeCameraNavigation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaPreviewCameraTest::RunTest(const FString&)
{
    auto construction = FPreviewScene::ConstructionValues{};
    construction.SetTransactional(false).SetCreatePhysicsScene(false).AllowAudioPlayback(false);
    auto scene = MakeShared<FAdvancedPreviewScene>(construction);
    auto parameters = FActorSpawnParameters{};
    parameters.ObjectFlags = RF_Transient;
    auto actor = scene->GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, parameters);
    if (!TestNotNull(TEXT("Navigation fixture uses an isolated preview actor"), actor)) return false;
    auto mesh = NewObject<UStaticMeshComponent>(actor, NAME_None, RF_Transient);
    mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    actor->SetRootComponent(mesh);
    actor->AddInstanceComponent(mesh);
    mesh->RegisterComponent();
    auto widget = SNew(SLiberaPreviewViewport, scene, actor);
    auto client = widget->GetViewportClient();
    auto wheel = FInputKeyEventArgs(client->Viewport, FInputDeviceId::CreateFromInternalId(0),
        EKeys::MouseScrollUp, IE_Pressed, uint64{0});
    auto initialLocation = client->GetViewLocation();
    TestTrue(TEXT("Mouse wheel is forwarded to native camera handling"), client->InputKey(wheel));
    TestFalse(TEXT("Native mouse-wheel dolly moves the camera"), client->GetViewLocation().Equals(initialLocation));

    auto navigationLocation = client->GetViewLocation();
    auto navigationRotation = client->GetViewRotation();
    mesh->SetWorldLocation(FVector(400, 250, 150));
    widget->Tick(FGeometry{}, FPlatformTime::Seconds(), 0);
    TestTrue(TEXT("Visible preview participates in native editor camera ticks"), client->IsVisible());
    TestTrue(TEXT("Preview content updates do not reset camera position"),
        client->GetViewLocation().Equals(navigationLocation));
    TestTrue(TEXT("Preview content updates do not reset camera orientation"),
        client->GetViewRotation().Equals(navigationRotation));

    auto frameKey = FKeyEvent(EKeys::F, FModifierKeysState{}, uint32{0}, false, uint32{0}, uint32{0});
    TestTrue(TEXT("Standard viewport command routing handles F"),
        widget->OnKeyDown(FGeometry{}, frameKey).IsEventHandled());
    TestTrue(TEXT("Framing updates the orbit pivot to the visible preview, not the user's level"),
        client->GetLookAtLocation().Equals(mesh->Bounds.GetBox().GetCenter()));
    return true;
}

#endif
