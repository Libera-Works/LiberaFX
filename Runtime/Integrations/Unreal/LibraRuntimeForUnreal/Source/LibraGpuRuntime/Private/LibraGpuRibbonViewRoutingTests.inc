// CPU view-routing predicate coverage. No proxy registration, assets, GPU work,
// actor/world creation, engine settings changes, draw or completion claim.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLibraGpuRibbonAuxiliaryViewRoutingTest,
    "Libra.GPU.Ribbon.AuxiliaryViewRouting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuRibbonAuxiliaryViewRoutingTest::RunTest(const FString&)
{
    auto flags = FEngineShowFlags(ESFIM_Game);
    auto family = FSceneViewFamilyContext(FSceneViewFamily::ConstructionValues(nullptr, nullptr, flags)
        .SetTime(FGameTime::CreateUndilated(0.0, 0.0f)));
    auto options = FSceneViewInitOptions{};
    options.ViewFamily = &family;
    options.SetViewRectangle(FIntRect(0, 0, 16, 16));
    options.ViewOrigin = FVector::ZeroVector;
    options.ViewRotationMatrix = FMatrix::Identity;
    options.ProjectionMatrix = FMatrix::Identity;
    auto view = FSceneView(options);

    // Include each capture kind independently, not only scene-capture cases.
    // All eight show-flag combinations use the same production predicate.
    for (auto captureMask = uint32{}; captureMask < 8; ++captureMask)
    {
        view.bIsSceneCapture = (captureMask & 1) != 0;
        view.bIsReflectionCapture = (captureMask & 2) != 0;
        view.bIsPlanarReflection = (captureMask & 4) != 0;
        const auto isMain = captureMask == 0;
        TestEqual(FString::Printf(TEXT("View selection mask%u"), captureMask),
            LibraGpuPrivate::isRibbonTargetView(view), isMain);
        for (auto unsupportedMask = uint32{}; unsupportedMask < 8; ++unsupportedMask)
        {
            flags.SetPostProcessing((unsupportedMask & 1) == 0);
            flags.SetPathTracing((unsupportedMask & 2) != 0);
            flags.SetMaterials((unsupportedMask & 4) == 0);
            TestEqual(FString::Printf(TEXT("Rejection capture%u flags%u"), captureMask, unsupportedMask),
                LibraGpuPrivate::shouldRejectRibbonViewFlags(view, flags),
                isMain && unsupportedMask != 0);
        }
    }
    // A sequence matters: an auxiliary capture must not poison the next main
    // view's routing. Capture classification has no scope/global mutation.
    view.bIsSceneCapture = true;
    view.bIsReflectionCapture = false;
    view.bIsPlanarReflection = false;
    flags.SetPostProcessing(false); // UE CaptureSceneColor path.
    TestFalse(TEXT("SceneColor capture is skipped, not a playback failure"),
        LibraGpuPrivate::isRibbonTargetView(view) ||
        LibraGpuPrivate::shouldRejectRibbonViewFlags(view, flags));
    view.bIsSceneCapture = false;
    flags.SetPostProcessing(true);
    flags.SetPathTracing(false);
    flags.SetMaterials(true);
    TestTrue(TEXT("Following main view is unaffected by the previous capture"),
        LibraGpuPrivate::isRibbonTargetView(view) &&
        !LibraGpuPrivate::shouldRejectRibbonViewFlags(view, flags));

    family.EngineShowFlags.SetMeshEdges(false);
    LibraGpuPrivate::prepareRibbonViewFamily(family);
    TestTrue(TEXT("Ordinary family does not allocate routing data"),
        family.GetExtentionData<LibraGpuPrivate::FRibbonViewRoutingData>() == nullptr);
    // UE ShowFlagOverride may enable MeshEdges after SetupViewFamily;
    // production preparation is in BeginRenderViewFamily, before renderer copy.
    family.EngineShowFlags = flags;
    family.EngineShowFlags.SetMeshEdges(true);
    auto previousCalls = uint32{};
    GetMeshEdgesViewFamilySettings(family).OnBeforeWireframeRender =
        [this, &previousCalls](FSceneViewFamily& wireframeFamily)
        {
            ++previousCalls;
            const auto routing = wireframeFamily.GetExtentionData<LibraGpuPrivate::FRibbonViewRoutingData>();
            TestTrue(TEXT("Prior MeshEdges callback sees authoritative child provenance"),
                routing && routing->meshEdgesAuxiliary);
        };
    LibraGpuPrivate::prepareRibbonViewFamily(family);
    LibraGpuPrivate::prepareRibbonViewFamily(family); // Multiple active effect extensions.
    TestTrue(TEXT("Installing the child hook does not classify the main family as auxiliary"),
        LibraGpuPrivate::isRibbonTargetView(view));
    for (auto unsupportedMask = uint32{}; unsupportedMask < 8; ++unsupportedMask)
    {
        auto mainFlags = family.EngineShowFlags;
        mainFlags.SetPostProcessing((unsupportedMask & 1) == 0);
        mainFlags.SetPathTracing((unsupportedMask & 2) != 0);
        mainFlags.SetMaterials((unsupportedMask & 4) == 0);
        TestEqual(FString::Printf(TEXT("MeshEdges MAIN rejection flags%u"), unsupportedMask),
            LibraGpuPrivate::shouldRejectRibbonViewFlags(view, mainFlags), unsupportedMask != 0);
    }

    // Reproduce MeshEdges' relevant clone shape, NOT a scene-capture flag.
    // The exported hook is invoked below just as RenderMeshEdges does, before
    // copying the family for the renderer. This does not execute that renderer.
    auto wireframeFlags = family.EngineShowFlags;
    wireframeFlags.SetMeshEdges(false);
    wireframeFlags.SetWireframe(true);
    wireframeFlags.SetLighting(false);
    wireframeFlags.SetPostProcessing(false);
    auto wireframeFamily = FSceneViewFamilyContext(
        FSceneViewFamily::ConstructionValues(nullptr, nullptr, wireframeFlags)
            .SetTime(FGameTime::CreateUndilated(0.0, 0.0f)));
    wireframeFamily.SceneCaptureSource = SCS_SceneColorSceneDepth;
    auto wireframeOptions = options;
    wireframeOptions.ViewFamily = &wireframeFamily;
    wireframeOptions.SceneViewStateInterface = nullptr;
    auto wireframeView = FSceneView(wireframeOptions);
    TestFalse(TEXT("MeshEdges-shaped clone has no capture flag"),
        wireframeView.bIsSceneCapture || wireframeView.bIsReflectionCapture || wireframeView.bIsPlanarReflection);
    TestTrue(TEXT("Untagged main with identical wireframe/SceneCaptureSource flags stays fail-closed"),
        LibraGpuPrivate::isRibbonTargetView(wireframeView) &&
        LibraGpuPrivate::shouldRejectRibbonViewFlags(wireframeView, wireframeFlags));

    GetMeshEdgesViewFamilySettings(family).OnBeforeWireframeRender(wireframeFamily);
    TestEqual(TEXT("Prior callback is preserved"), previousCalls, uint32(1));
    TestFalse(TEXT("Authoritatively tagged MeshEdges child is not a Ribbon target"),
        LibraGpuPrivate::isRibbonTargetView(wireframeView));
    for (auto unsupportedMask = uint32{}; unsupportedMask < 8; ++unsupportedMask)
    {
        auto childFlags = wireframeFlags;
        childFlags.SetPostProcessing((unsupportedMask & 1) == 0);
        childFlags.SetPathTracing((unsupportedMask & 2) != 0);
        childFlags.SetMaterials((unsupportedMask & 4) == 0);
        TestFalse(FString::Printf(TEXT("MeshEdges CHILD does not reject scope flags%u"), unsupportedMask),
            LibraGpuPrivate::shouldRejectRibbonViewFlags(wireframeView, childFlags));
    }

    // FViewFamilyInfo uses this public base-copy constructor in UE5.8.
    // No renderer creation, GPU submission, render thread or fence is exercised.
    auto rendererFamily = FSceneViewFamily(wireframeFamily);
    wireframeView.Family = &rendererFamily;
    TestTrue(TEXT("Renderer family copy retains shared provenance"),
        rendererFamily.GetExtentionData<LibraGpuPrivate::FRibbonViewRoutingData>() ==
        wireframeFamily.GetExtentionData<LibraGpuPrivate::FRibbonViewRoutingData>());
    TestFalse(TEXT("Renderer family copy is also excluded"),
        LibraGpuPrivate::isRibbonTargetView(wireframeView) ||
        LibraGpuPrivate::shouldRejectRibbonViewFlags(wireframeView, wireframeFlags));
    auto copiedMainFamily = FSceneViewFamily(family);
    view.Family = &copiedMainFamily;
    TestTrue(TEXT("Child tagging cannot poison main renderer family"),
        LibraGpuPrivate::isRibbonTargetView(view));
    view.Family = &family;
    wireframeView.Family = &wireframeFamily;
    return !HasAnyErrors(); // Not an engine capture/main-view rendering or scope/fence integration test.
}
