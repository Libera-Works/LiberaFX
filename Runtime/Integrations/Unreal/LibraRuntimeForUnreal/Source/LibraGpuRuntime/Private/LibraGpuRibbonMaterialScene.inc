// Real material consumer. Only renderer-issued pre-postprocess views enter
// this function; the old post-tonemap white diagnostic never handles approval.
BEGIN_SHADER_PARAMETER_STRUCT(FLibraGpuRibbonMaterialRasterParameters,)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonVS::FParameters, VS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuRibbonMaterialPS::FParameters, PS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuSharedSpriteVS::FParameters, SpriteVS)
    SHADER_PARAMETER_STRUCT_INCLUDE(FLibraGpuSharedSpritePS::FParameters, SpritePS)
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
        owner->TopologyId != state->SharedTopologyId ||
        owner->SpriteRendererId != state->SharedSpriteRendererId ||
        material->Descriptor.TopologyId != state->SharedTopologyId ||
        material->Descriptor.SpriteRendererId != state->SharedSpriteRendererId ||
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
    if (!control->Visible.load())
    {
        return; // Hide both consumers without revoking their simulation/history.
    }
    const auto lease = MakeShared<FLibraGpuParticleConsumerLease, ESPMode::ThreadSafe>(
        owner, admission, selector);
    const auto sharedSprite = state->SharedTopologyId.IsValid();
    const auto completion = RHICreateGPUFence(TEXT("LibraGpu.RibbonActualMaterialConsumer"));
    const auto spriteCompletion = sharedSprite
        ? RHICreateGPUFence(TEXT("LibraGpu.SharedTopologySpriteConsumer")) : FGPUFenceRHIRef{};
    if (!completion || (sharedSprite && !spriteCompletion))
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
    parameters->VS.LocalToWorld = state->bCanonicalSimulation ? state->DrawTransform : FMatrix44f::Identity;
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
    if (!globalShaders || !globalShaders->HasShader(&FLibraGpuRibbonVS::GetStaticType(), 0))
    {
        fail(18);
        return;
    }
    TShaderMapRef<FLibraGpuRibbonVS> vertexShader(globalShaders);
    auto spriteVertexShader = TShaderRef<FLibraGpuSharedSpriteVS>{};
    auto spritePixelShader = TShaderRef<FLibraGpuSharedSpritePS>{};
    if (sharedSprite)
    {
        if (!state->SharedSpriteRendererId.IsValid() ||
            !owner->Particles || !owner->IdentityIds || !owner->RibbonTopologyState ||
            !globalShaders->HasShader(&FLibraGpuSharedSpriteVS::GetStaticType(), 0) ||
            !globalShaders->HasShader(&FLibraGpuSharedSpritePS::GetStaticType(), 0))
        {
            fail(18);
            return; // Cannot silently render only one authored consumer.
        }
        spriteVertexShader = TShaderMapRef<FLibraGpuSharedSpriteVS>(globalShaders);
        spritePixelShader = TShaderMapRef<FLibraGpuSharedSpritePS>(globalShaders);
        parameters->SpriteVS.Particles = graph.CreateSRV(graph.RegisterExternalBuffer(owner->Particles));
        parameters->SpriteVS.BirthIds = graph.CreateSRV(graph.RegisterExternalBuffer(owner->IdentityIds));
        parameters->SpriteVS.TopologyState = graph.CreateSRV(graph.RegisterExternalBuffer(owner->RibbonTopologyState));
        parameters->SpriteVS.MeshState = parameters->VS.MeshState;
        parameters->SpriteVS.ParticleReceipt = parameters->VS.ParticleReceipt;
        parameters->SpriteVS.ParticleSelector = parameters->VS.ParticleSelector;
        parameters->SpriteVS.Guard = parameters->VS.Guard;
        parameters->SpriteVS.ExpectedScopeNonce = parameters->VS.ExpectedScopeNonce;
        parameters->SpriteVS.ExpectedSelector = selector;
        parameters->SpriteVS.Capacity = state->Capacity;
        parameters->SpriteVS.Planes = state->RibbonPlanes;
        parameters->SpriteVS.Profile = state->RibbonProfile;
        parameters->SpriteVS.TrailPoints = state->RibbonTrailPoints;
        parameters->SpriteVS.LocalToWorld = parameters->VS.LocalToWorld;
        parameters->SpriteVS.ViewProjection = parameters->VS.ViewProjection;
        parameters->SpriteVS.PreViewTranslation = parameters->VS.PreViewTranslation;
        parameters->SpriteVS.CameraRight = FVector3f(view.GetViewRight());
        parameters->SpriteVS.CameraUp = FVector3f(view.GetViewUp());
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
        parameters->SpritePS.PreExposure = view.PreExposure;
#else
        parameters->SpritePS.PreExposure = 1.0f;
#endif
    }
    if (!CanBuildLibraGpuRibbonView(*state, *owner, view.GetFeatureLevel()))
    {
        fail(18);
        return; // No old camera/geometry fallback when a derived shader is unavailable.
    }
    const auto geometryCompletion = RHICreateGPUFence(TEXT("LibraGpu.RibbonViewSourceRead"));
    if (!geometryCompletion || !owner->RegisterConsumer(geometryCompletion))
    {
        fail(19);
        return;
    }
    const auto viewGeometry = BuildLibraGpuRibbonView(graph, view, *state, *owner);
    parameters->VS.RibbonVertices = graph.CreateSRV(viewGeometry.Vertices);
    parameters->VS.MeshState = graph.CreateSRV(viewGeometry.Mesh);
    parameters->VS.Guard = graph.CreateSRV(viewGeometry.Guard);
    parameters->IndirectArgs = viewGeometry.DrawArgs;
    if (sharedSprite)
    {
        parameters->SpriteVS.MeshState = parameters->VS.MeshState;
        parameters->SpriteVS.Guard = parameters->VS.Guard;
    }
    graph.AddPass(RDG_EVENT_NAME("LibraGpu.PrivateRibbonActualMaterial"), parameters,
        ERDGPassFlags::Raster | ERDGPassFlags::NeverParallel,
        [parameters, vertexShader, pixelShader, lease, material, completion, rect, state, control,
            sharedSprite, spriteVertexShader, spritePixelShader, spriteCompletion, &view](FRHICommandList& list)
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
            if (sharedSprite && !lease->Owner->RegisterConsumer(spriteCompletion))
            {
                control->Failure.store(19);
                control->Admission->close();
                state->ScopeEpoch->close();
                // First registered dependency must be written even though no
                // draw was submitted. Do not quarantine a known-empty command.
                list.WriteGPUFence(completion);
                return;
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
                const auto canSubmit = lease->CanSubmit() && material->IsCurrent();
                if (canSubmit && control->Visible.load())
                {
                    // This is one batch admission. A stop after this boundary
                    // revokes future batches, not the second half of a batch
                    // already admitted with both physical fences and pins.
                    list.SetStreamSource(0, nullptr, 0);
                    list.DrawIndexedPrimitiveIndirect(parameters->IndexBuffer->GetRHI(),
                        parameters->IndirectArgs->GetRHI(), 0);
                    list.WriteGPUFence(completion);
                    if (sharedSprite)
                    {
                        // Same immutable lease/scope/epoch/receipt. Never re-run
                        // simulation/history/Topology for this consumer.
                        pipeline.RasterizerState = TStaticRasterizerState<FM_Solid, CM_None>::GetRHI();
                        pipeline.BoundShaderState.VertexShaderRHI = spriteVertexShader.GetVertexShader();
                        pipeline.BoundShaderState.PixelShaderRHI = spritePixelShader.GetPixelShader();
                        SetGraphicsPipelineState(list, pipeline, 0);
                        SetShaderParameters(list, spriteVertexShader, spriteVertexShader.GetVertexShader(), parameters->SpriteVS);
                        SetShaderParameters(list, spritePixelShader, spritePixelShader.GetPixelShader(), parameters->SpritePS);
                        list.DrawPrimitive(0, 2, state->Capacity);
                    }
                }
                else
                {
                    if (!canSubmit)
                    {
                        control->Failure.store(20);
                        control->Admission->close();
                        state->ScopeEpoch->close();
                    }
                    list.WriteGPUFence(completion);
                }
            }
            else
            {
                control->Failure.store(20);
                control->Admission->close();
                state->ScopeEpoch->close();
                list.WriteGPUFence(completion); // Registered but no draw.
            }
            if (sharedSprite)
            {
                list.WriteGPUFence(spriteCompletion);
            }
        });
    FenceLibraGpuRibbonView(graph, viewGeometry, lease, geometryCompletion);
}
