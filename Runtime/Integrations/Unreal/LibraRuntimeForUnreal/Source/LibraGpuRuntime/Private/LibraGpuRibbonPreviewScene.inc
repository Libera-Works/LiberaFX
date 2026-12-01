BEGIN_SHADER_PARAMETER_STRUCT(FLibraGpuRibbonPreviewRasterParameters,)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonVS::FParameters, VS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonPreviewPS::FParameters, PS)
    RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

static void AddLibraGpuRibbonPreviewScenePass(FRDGBuilder& graph, const FSceneView& view,
    const FPostProcessingInputs& inputs, const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& state)
{
    const auto control = state->GpuRibbonPlayback;
    const auto preview = control ? control->Preview : nullptr;
    const auto fail = [state, control]()
    {
        if (control)
        {
            control->Failure.store(30);
            control->Admission->close();
        }
        state->ScopeEpoch->close();
    };
    if (!preview || !preview->current() || !control->Source ||
        !view.Family || view.Family->Scene != control->TargetScene ||
        !view.Family->EngineShowFlags.PostProcessing || view.Family->EngineShowFlags.PathTracing ||
        !view.bIsViewInfo || view.bIsSceneCapture || view.bIsReflectionCapture ||
        view.StereoPass != EStereoscopicPass::eSSP_FULL ||
        view.GetFeatureLevel() != preview->featureLevel || !inputs.SceneTextures)
    {
        fail();
        return;
    }
    const auto target = (*inputs.SceneTextures)->SceneColorTexture;
    const auto depth = (*inputs.SceneTextures)->SceneDepthTexture;
    const auto rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(view);
    if (!target || !depth || target->Desc.NumSamples != 1 || depth->Desc.NumSamples != 1 ||
        !EnumHasAnyFlags(target->Desc.Flags, TexCreate_RenderTargetable) ||
        !EnumHasAnyFlags(depth->Desc.Flags, TexCreate_DepthStencilTargetable) ||
        target->Desc.Extent != depth->Desc.Extent || rect.Min.X < 0 || rect.Min.Y < 0 ||
        rect.Width() <= 0 || rect.Height() <= 0 ||
        rect.Max.X > target->Desc.Extent.X || rect.Max.Y > target->Desc.Extent.Y)
    {
        fail();
        return;
    }
    const auto owner = control->Source.ToSharedRef();
    if (!owner->ParticleReceipt)
    {
        return; // Empty initialization is not previous-frame fallback.
    }
    if (!owner->RibbonGuard || !owner->RibbonState || !owner->RibbonVertices ||
        owner->MaterialLifetime.get() != preview.get() || owner->RibbonPlanes != state->RibbonPlanes ||
        owner->RibbonProfile != state->RibbonProfile || owner->RibbonTrailPoints != state->RibbonTrailPoints)
    {
        fail();
        return;
    }
    const auto selector = (((owner->RecordedSourceSelector >> 1) + 1) << 1) |
        ((owner->RecordedSourceSelector & 1) ^ 1);
    const auto key = liberafx::gpu::OrderedRibbonWire::DisplayKey{
        owner->RecordedScope, owner->RecordedNonce, selector, uint32(state->Capacity), state->RibbonPlanes, state->RibbonProfile, state->RibbonTrailPoints};
    if (!key.valid())
    {
        fail();
        return;
    }
    const auto lease = MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(
        owner, liberafx::gpu::captureGeneration(control->Admission), selector);
    const auto fence = RHICreateGPUFence(TEXT("LibraGpu.VertexRgbaPreviewConsumer"));
    if (!fence)
    {
        fail();
        return;
    }
    auto parameters = graph.AllocParameters<FLibraGpuRibbonPreviewRasterParameters>();
    parameters->VS.RibbonVertices = graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonVertices));
    parameters->VS.MeshState = graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonState));
    parameters->VS.ParticleReceipt = graph.CreateSRV(graph.RegisterExternalBuffer(owner->ParticleReceipt));
    parameters->VS.ParticleSelector = graph.CreateSRV(graph.RegisterExternalBuffer(owner->FrameSelector));
    parameters->VS.Guard = graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonGuard));
    parameters->IndirectArgs = state->RibbonPlanes == 2 || state->RibbonProfile || state->RibbonTrailPoints ? graph.RegisterExternalBuffer(owner->RibbonGuard) : nullptr;
    parameters->VS.ExpectedScopeNonce = FUintVector4(uint32(key.scope), uint32(key.scope >> 32),
        uint32(key.nonce), uint32(key.nonce >> 32));
    parameters->VS.ExpectedSelector = selector;
    parameters->VS.Capacity = state->Capacity;
    parameters->VS.Planes = state->RibbonPlanes;
    parameters->VS.Profile = state->RibbonProfile;
    parameters->VS.TrailPoints = state->RibbonTrailPoints;
    parameters->VS.ViewProjection = FMatrix44f(view.ViewMatrices.GetTranslatedViewProjectionMatrix());
    parameters->VS.PreViewTranslation = FVector3f(view.ViewMatrices.GetPreViewTranslation());
    parameters->PS.View = view.ViewUniformBuffer;
    parameters->RenderTargets[0] = FRenderTargetBinding(target, ERenderTargetLoadAction::ELoad);
    parameters->RenderTargets.DepthStencil = FDepthStencilBinding(depth,
        ERenderTargetLoadAction::ELoad, ERenderTargetLoadAction::ENoAction,
        FExclusiveDepthStencil::DepthRead_StencilNop);
    graph.AddPass(RDG_EVENT_NAME("LibraGpu.PIEVertexRgbaPreview"), parameters,
        ERDGPassFlags::Raster | ERDGPassFlags::NeverParallel,
        [parameters, preview, lease, fence, rect, state, control, fail](FRHICommandList& commands)
        {
            if (!commands.GetGPUMask().HasSingleIndex())
            {
                fail();
                return;
            }
            if (!lease->Owner->RegisterConsumer(fence))
            {
                fail();
                return;
            }
            if (lease->CanSubmit() && preview->current())
            {
                FGraphicsPipelineStateInitializer pipeline;
                commands.ApplyCachedRenderTargets(pipeline);
                pipeline.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha, BF_InverseSourceAlpha>::GetRHI();
                pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
                pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI();
                pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
                pipeline.BoundShaderState.VertexShaderRHI = preview->vertex.rhi;
                pipeline.BoundShaderState.PixelShaderRHI = preview->pixel.rhi;
                pipeline.PrimitiveType = PT_TriangleList;
                SetGraphicsPipelineState(commands, pipeline, 0);
                commands.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
                preview->vertex.set(commands, parameters->VS);
                preview->pixel.set(commands, parameters->PS);
                if (lease->CanSubmit() && preview->current())
                {
                    commands.SetStreamSource(0, nullptr, 0);
                    if (state->RibbonPlanes == 2 || state->RibbonProfile || state->RibbonTrailPoints)
                    {
                        commands.DrawPrimitiveIndirect(parameters->IndirectArgs->GetRHI(), 8 * sizeof(uint32));
                    }
                    else
                    {
                        commands.DrawPrimitive(0, state->Capacity * 2, 1);
                    }
                }
            }
            commands.WriteGPUFence(fence);
        });
}
