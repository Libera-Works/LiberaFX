// Real material consumer. Only renderer-issued pre-postprocess views enter
// this function; the old post-tonemap white diagnostic never handles approval.
BEGIN_SHADER_PARAMETER_STRUCT(FLibraGpuRibbonMaterialRasterParameters,)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonVS::FParameters, VS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonMaterialPS::FParameters, PS)
    RDG_BUFFER_ACCESS(IndirectArgs, ERHIAccess::IndirectArgs)
    RDG_BUFFER_ACCESS(IndexBuffer, ERHIAccess::VertexOrIndexBuffer)
    RENDER_TARGET_BINDING_SLOTS()
END_SHADER_PARAMETER_STRUCT()

static void AddLibraGpuRibbonMaterialScenePass(FRDGBuilder& graph, const FSceneView& view,
    const FPostProcessingInputs& inputs,
    const TSharedRef<FLibraGpuState, ESPMode::ThreadSafe>& state)
{
    check(IsInRenderingThread());
    const auto control = state->GpuRibbonPlayback;
    const auto material = control ? control->Material : nullptr;
    const auto fail = [state, control](uint32 code)
    {
        if (control)
        {
            control->Failure.store(code);
            control->Admission->close();
        }
        state->ScopeEpoch->close();
    };
    if (!control || !material || !control->Source || !material->IsCurrent())
    {
        fail(13);
        return;
    }
    if (!view.Family || !view.Family->EngineShowFlags.PostProcessing ||
        view.Family->EngineShowFlags.PathTracing || !view.Family->EngineShowFlags.Materials ||
        !view.bIsViewInfo || view.bIsSceneCapture || view.bIsReflectionCapture ||
        view.StereoPass != EStereoscopicPass::eSSP_FULL ||
        !inputs.SceneTextures || !material->CanDraw(view.GetFeatureLevel()))
    {
        fail(14);
        return;
    }
    const auto target = (*inputs.SceneTextures)->SceneColorTexture;
    const auto depth = (*inputs.SceneTextures)->SceneDepthTexture;
    const auto rect = UE::FXRenderingUtils::GetRawViewRectUnsafe(view);
    if (!target || !depth || target->Desc.NumSamples != 1 || depth->Desc.NumSamples != 1 ||
        !EnumHasAnyFlags(target->Desc.Flags, TexCreate_RenderTargetable) ||
        !EnumHasAnyFlags(depth->Desc.Flags, TexCreate_DepthStencilTargetable) ||
        target->Desc.Extent != depth->Desc.Extent ||
        rect.Min.X < 0 || rect.Min.Y < 0 || rect.Width() <= 0 || rect.Height() <= 0 ||
        rect.Max.X > target->Desc.Extent.X || rect.Max.Y > target->Desc.Extent.Y)
    {
        fail(15); // MSAA/invalid target unsupported, not an incorrect viewport fallback.
        return;
    }
    const auto owner = control->Source.ToSharedRef();
    const auto admission = liberafx::gpu::captureGeneration(control->Admission);
    if (!owner->ParticleReceipt)
    {
        return; // Explicitly empty bootstrap; no old-generation fallback.
    }
    if (!owner->RibbonGuard || !owner->RibbonState || !owner->RibbonVertices ||
        !owner->RibbonIndices || !owner->RibbonDrawArgs ||
        owner->MaterialLifetime.get() != material.get() || owner->RibbonPlanes != state->RibbonPlanes ||
        owner->RibbonProfile != state->RibbonProfile ||
        owner->RibbonTrailPoints != state->RibbonTrailPoints ||
        !liberafx::gpu::captureGeneration(owner->ScopeEpoch).isCurrent() ||
        !liberafx::gpu::captureGeneration(owner->Epoch).isCurrent() || !admission.isCurrent())
    {
        fail(16);
        return;
    }
    const auto selector = (((owner->RecordedSourceSelector >> 1) + 1) << 1) |
        ((owner->RecordedSourceSelector & 1) ^ 1);
    const auto key = liberafx::gpu::OrderedRibbonWire::DisplayKey{
        owner->RecordedScope, owner->RecordedNonce, selector, uint32(state->Capacity), state->RibbonPlanes, state->RibbonProfile, state->RibbonTrailPoints};
    if (!key.valid())
    {
        fail(16);
        return;
    }
    const auto lease = MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(
        owner, admission, selector);
    const auto completion = RHICreateGPUFence(TEXT("LibraGpu.RibbonActualMaterialConsumer"));
    if (!completion)
    {
        fail(17);
        return;
    }
    auto parameters = graph.AllocParameters<FLibraGpuRibbonMaterialRasterParameters>();
    parameters->VS.RibbonVertices = graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonVertices));
    parameters->VS.MeshState = graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonState));
    parameters->VS.ParticleReceipt = graph.CreateSRV(graph.RegisterExternalBuffer(owner->ParticleReceipt));
    parameters->VS.ParticleSelector = graph.CreateSRV(graph.RegisterExternalBuffer(owner->FrameSelector));
    parameters->VS.Guard = graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonGuard));
    parameters->IndirectArgs = graph.RegisterExternalBuffer(owner->RibbonDrawArgs);
    parameters->IndexBuffer = graph.RegisterExternalBuffer(owner->RibbonIndices);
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
    const auto pixelShader = material->ShaderMap->GetShader<FLibraGpuRibbonMaterialPS>();
    if (!pixelShader.IsValid())
    {
        fail(18);
        return;
    }
    const auto globalShaders = GetGlobalShaderMap(view.GetFeatureLevel());
    if (!globalShaders || !globalShaders->HasShader(&FLibraGpuRibbonVS::StaticType, 0))
    {
        fail(18);
        return;
    }
    TShaderMapRef<FLibraGpuRibbonVS> vertexShader(globalShaders);
    graph.AddPass(RDG_EVENT_NAME("LibraGpu.PrivateRibbonActualMaterial"), parameters,
        ERDGPassFlags::Raster | ERDGPassFlags::NeverParallel,
        [parameters, vertexShader, pixelShader, lease, material, completion, rect, state, control,
            &view](FRHICommandList& list)
        {
            if (!list.GetGPUMask().HasSingleIndex())
            {
                control->Failure.store(14);
                control->Admission->close();
                state->ScopeEpoch->close();
                return; // No consumer was submitted/registered.
            }
            if (!lease->Owner->RegisterConsumer(completion))
            {
                control->Failure.store(19);
                control->Admission->close();
                state->ScopeEpoch->close();
                return; // Failed fence registration intentionally prevents unsafe reuse.
            }
            if (lease->CanSubmit() && material->CanDraw(view.GetFeatureLevel()))
            {
                FGraphicsPipelineStateInitializer pipeline;
                list.ApplyCachedRenderTargets(pipeline);
                // Preserve scene alpha; unlit emissive is pre-exposed in PS.
                pipeline.BlendState = TStaticBlendState<CW_RGB, BO_Add, BF_SourceAlpha,
                    BF_InverseSourceAlpha>::GetRHI();
                pipeline.RasterizerState = material->bTwoSided ?
                    TStaticRasterizerState<FM_Solid, CM_None>::GetRHI() :
                    TStaticRasterizerState<FM_Solid, CM_CW>::GetRHI();
                pipeline.DepthStencilState = TStaticDepthStencilState<false, CF_DepthNearOrEqual>::GetRHI();
                pipeline.BoundShaderState.VertexDeclarationRHI = GEmptyVertexDeclaration.VertexDeclarationRHI;
                pipeline.BoundShaderState.VertexShaderRHI = vertexShader.GetVertexShader();
                pipeline.BoundShaderState.PixelShaderRHI = pixelShader.GetPixelShader();
                pipeline.PrimitiveType = PT_TriangleList;
                SetGraphicsPipelineState(list, pipeline, 0);
                list.SetViewport(rect.Min.X, rect.Min.Y, 0, rect.Max.X, rect.Max.Y, 1);
                SetShaderParameters(list, vertexShader, vertexShader.GetVertexShader(), parameters->VS);
                // Preserve UE's mutable TextureReferenceRHI bindings. Freezing
                // physical textures here would ignore later streamed mip sets.
                SetShaderParametersMixedPS(list, pixelShader, parameters->PS, view,
                    material->Proxy, *material->Resource);
                // Recheck the independent authority and scope at the actual
                // submit boundary. Already submitted work keeps old pins.
                if (lease->CanSubmit() && material->IsCurrent())
                {
                    list.SetStreamSource(0, nullptr, 0);
                    list.DrawIndexedPrimitiveIndirect(parameters->IndexBuffer->GetRHI(),
                        parameters->IndirectArgs->GetRHI(), 0);
                }
            }
            else
            {
                control->Failure.store(20);
                control->Admission->close();
                state->ScopeEpoch->close();
            }
            list.WriteGPUFence(completion); // After the actual consumer commands.
        });
}
