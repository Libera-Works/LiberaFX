// Included inside Impl, LIBERAFX_GODOT_TEST_HOOKS ONLY.
// Owned RD target, no SceneTree/RID/material/texture alias export. The raster
// pass reads actual geometry/receipt/Guard buffers, never a downloaded mesh.
enum class RibbonRasterPurpose { ValidationOnly, Playback };

struct RibbonRasterResources final {
    std::shared_ptr<Impl> context;
    std::shared_ptr<const Emitter> owner;
    gpu::VerificationHostFrame::Frame host;
    gpu::GenerationTicket physical, scope;
    gpu::OrderedRibbonWire::DisplayKey key;
    RenderingServer* server = nullptr;
    std::uint64_t serverIdentity=0, deviceIdentity=0;
    RID target, framebuffer, uniforms;
    bool submitted = false, closed = false, completed = false;
    // Installed before native work. Unknown acknowledgement/completion retains
    // the whole cohort AND callback context, not merely leaked numeric RIDs.
    std::shared_ptr<RibbonRasterResources> retention;
};

struct RibbonRasterWork final {
    std::shared_ptr<RibbonRasterResources> resources;
    std::function<Result(RibbonRasterWork&)> task;
    PackedByteArray pixels;
    std::array<std::uint32_t,9> receipt{};
    Result result = Result::NotReady;
    std::atomic<bool> done{false};
};

static auto ribbonRasterTask(const std::shared_ptr<RibbonRasterWork>& work) -> Result
{
    const auto& state = work->resources;
    if (!Thread::is_main_thread() || !state->server || RenderingServer::get_singleton() != state->server ||
        state->server->get_instance_id()!=state->serverIdentity)
    {
        return Result::NotReady;
    }
    if (!state->context->queue->enqueue([work]()
        {
            const auto& resources = work->resources;
            if (RenderingServer::get_singleton() == resources->server &&
                resources->server->get_instance_id()==resources->serverIdentity &&
                resources->server->get_rendering_device() == resources->context->device &&
                resources->context->device->get_instance_id()==resources->deviceIdentity)
            {
                try
                {
                    work->result = work->task(*work);
                }
                catch (...)
                {
                    work->result = Result::NotReady;
                }
            }
            work->done.store(true,std::memory_order_release);
        }))
    {
        return Result::NotReady;
    }
    state->server->force_sync(); // CPU queue acknowledgement, NOT GPU completion.
    return work->done.load(std::memory_order_acquire) ? work->result : Result::NotReady;
}

struct SelectedRibbonRaster final {
    std::shared_ptr<RibbonRasterResources> resources;
    ~SelectedRibbonRaster()
    {
        if (!resources)
        {
            return;
        }
        try
        {
            auto work=std::make_shared<RibbonRasterWork>();
            work->resources=resources;
            work->task=[](RibbonRasterWork& task) -> Result
            {
                auto& state=*task.resources;
                state.closed=true; // No automatic scene/camera submissions ever existed.
                // Validation-only Godot 4.7.0 stable: this drains all frame
                // commands and actual driver fences AFTER the one-shot draw.
                // Never promote this blocking readback to a playback consumer.
                const auto proof=state.context->device->buffer_get_data(state.owner->particles,0,4);
                if (proof.size()!=4)
                {
                    return Result::NotReady;
                }
                auto& device=*state.context->device;
                if (state.uniforms.is_valid() && device.uniform_set_is_valid(state.uniforms))
                {
                    device.free_rid(state.uniforms);
                }
                state.uniforms=RID{};
                for (auto* handle : {&state.framebuffer,&state.target})
                {
                    if (handle->is_valid())
                    {
                        device.free_rid(*handle);
                        *handle=RID{};
                    }
                }
                state.completed=true;
                ++state.context->ribbonRastersCompleted;
                return Result::Ok;
            };
            if (ribbonRasterTask(work)==Result::Ok)
            {
                resources->retention.reset(); // Main-thread final Host/geometry owner release.
                return;
            }
        }
        catch (...)
        {
            // Failed allocation/queue/wait must not reclaim the owner or context.
        }
        ++resources->context->ribbonRasterRetirementsUnproved;
        UtilityFunctions::push_error("GPU Ribbon raster completion unproved; complete cohort quarantined");
    }
};

auto prepareRibbonRaster(const FrameProposal& proposal, std::shared_ptr<SelectedRibbonRaster>& output,
    String& error, RibbonRasterPurpose purpose) -> Result
{
    // Completion and GPU acceptance are DIFFERENT authorities. No public SDK
    // fence/status contract is established for this bridge. Even a completed
    // timestamp cannot say that the Guard accepted the candidate. NO playback
    // caller flag, force_sync or Host ACK substitutes for either proof.
    if (purpose!=RibbonRasterPurpose::ValidationOnly)
    {
        return fail(error,"GPU Ribbon playback raster requires proven non-readback acceptance and completion",Result::NotReady);
    }
    const auto created=ribbonRastersCreated.load(std::memory_order_acquire);
    const auto completed=ribbonRastersCompleted.load(std::memory_order_acquire);
    if (created==std::numeric_limits<std::uint64_t>::max() || completed>created || created-completed>=8)
    {
        return fail(error,"GPU Ribbon raster cohort cap reached; unknown completion cannot release a slot",Result::NotReady);
    }
    const auto& version=godot::gdextension_interface::godot_version;
    const auto& owner=proposal.candidate;
    if (!Thread::is_main_thread() || stopping || output || !owner || !proposal.host ||
        !proposal.host->isCurrent() || proposal.host->terminal() || !owner->privateValidation ||
        !owner->privateSelectionFixture || !owner->writeSealed || owner->verificationHost!=proposal.host ||
        !proposal.expected || !proposal.expected->gpuRibbon ||
        !proposal.expected->owner || !proposal.expected->host ||
        !proposal.host->isPreparedFrom(proposal.expected->host) ||
        proposal.host->clock().effectTime!=proposal.elapsed || proposal.host->clock().realTime!=proposal.elapsed ||
        proposal.host->clock().effectDelta!=proposal.delta || proposal.host->clock().realDelta!=proposal.delta ||
        owner->ribbonTime!=float(proposal.elapsed) ||
        proposal.admissionTicket.origin!=proposal.expected->admission ||
        proposal.physicalTicket.origin!=proposal.expected->owner->epoch ||
        owner->sourceTicket.origin!=proposal.expected->owner->scopeEpoch ||
        !proposal.admissionTicket.isCurrent() || !proposal.physicalTicket.isCurrent() ||
        !owner->sourceTicket.isCurrent() || !gpu::captureGeneration(owner->epoch).isCurrent() ||
        version.major!=4 || version.minor!=7 || version.patch!=0 || !version.status ||
        std::strcmp(version.status,"stable")!=0)
    {
        return fail(error,"Ribbon raster requires the owned root validation fixture on Godot 4.7.0 stable",Result::NotReady);
    }
    const auto defaults=RibbonOptions{};
    const auto& options=owner->ribbonOptions?*owner->ribbonOptions:defaults;
    auto key=gpu::OrderedRibbonWire::DisplayKey{owner->recordedScope,owner->recordedNonce,
        (((owner->recordedSourceSelector>>1)+1)<<1)|((owner->recordedSourceSelector&1)^1),
        owner->capacity,options.planes,options.profile(),options.trailPoints};
    if (!options.valid(owner->capacity) || !key.valid() || owner->startTime!=0 || owner->instanceId!=0 ||
        !owner->ribbonVertices.is_valid() || !owner->ribbonState.is_valid() ||
        !owner->particleReceipt.is_valid() || !owner->frameSelector.is_valid() || !owner->ribbonGuard.is_valid())
    {
        return fail(error,"Ribbon raster identity/capacity/options/buffers are invalid",Result::NotReady);
    }
    auto consumer=std::make_shared<SelectedRibbonRaster>();
    auto resources=std::make_shared<RibbonRasterResources>();
    resources->context=shared_from_this(); resources->owner=owner; resources->host=proposal.host;
    resources->physical=gpu::captureGeneration(owner->epoch); resources->scope=owner->sourceTicket;
    resources->key=key; resources->server=RenderingServer::get_singleton();
    if (!resources->server || resources->server->get_rendering_device()!=device)
    {
        return fail(error,"GPU Ribbon raster device identity changed",Result::NotReady);
    }
    resources->serverIdentity=resources->server->get_instance_id();
    resources->deviceIdentity=device->get_instance_id();
    consumer->resources=resources;
    resources->retention=resources;
    ++ribbonRastersCreated;
    auto work=std::make_shared<RibbonRasterWork>();
    work->resources=resources;
    work->task=[](RibbonRasterWork& task) -> Result
    {
        auto& state=*task.resources;
        auto& context=*state.context;
        auto& device=*context.device;
        if (context.stopping || !state.physical.isCurrent() || !state.scope.isCurrent())
        {
            return Result::NotReady;
        }
        const auto usage=BitField<RenderingDevice::TextureUsageBits>(
            RenderingDevice::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT|RenderingDevice::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
        if (!device.texture_is_format_supported_for_usage(RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM,usage) ||
            device.limit_get(RenderingDevice::LIMIT_MAX_STORAGE_BUFFERS_PER_SHADER_STAGE)<5)
        {
            return Result::NotReady;
        }
        auto format=Ref<RDTextureFormat>{}; format.instantiate();
        format->set_texture_type(RenderingDevice::TEXTURE_TYPE_2D);
        format->set_format(RenderingDevice::DATA_FORMAT_R8G8B8A8_UNORM);
        format->set_width(128); format->set_height(128); format->set_depth(1);
        format->set_array_layers(1); format->set_mipmaps(1); format->set_usage_bits(usage);
        auto view=Ref<RDTextureView>{}; view.instantiate();
        state.target=device.texture_create(format,view);
        if (!state.target.is_valid())
        {
            return Result::NotReady;
        }
        auto targets=TypedArray<RID>{}; targets.append(state.target);
        state.framebuffer=device.framebuffer_create(targets);
        if (!state.framebuffer.is_valid())
        {
            return Result::NotReady;
        }
        const auto framebufferFormat=device.framebuffer_get_format(state.framebuffer);
        if (!context.ribbonDrawShader.is_valid())
        {
            auto text=Ref<RDShaderSource>{}; text.instantiate();
            text->set_stage_source(RenderingDevice::SHADER_STAGE_VERTEX,ribbonDrawVertexSource);
            text->set_stage_source(RenderingDevice::SHADER_STAGE_FRAGMENT,ribbonDrawFragmentSource);
            const auto spirv=device.shader_compile_spirv_from_source(text);
            if (spirv.is_null() || !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_VERTEX).is_empty() ||
                !spirv->get_stage_compile_error(RenderingDevice::SHADER_STAGE_FRAGMENT).is_empty())
            {
                return Result::NotReady;
            }
            context.ribbonDrawShader=device.shader_create_from_spirv(spirv,"LibraFX validation GPU Ribbon raster");
        }
        if (!context.ribbonDrawShader.is_valid())
        {
            return Result::NotReady;
        }
        if (!context.ribbonDrawPipeline.is_valid())
        {
            auto raster=Ref<RDPipelineRasterizationState>{}; raster.instantiate();
            raster->set_cull_mode(RenderingDevice::POLYGON_CULL_DISABLED);
            auto multisample=Ref<RDPipelineMultisampleState>{}; multisample.instantiate();
            auto depth=Ref<RDPipelineDepthStencilState>{}; depth.instantiate();
            depth->set_enable_depth_test(false); depth->set_enable_depth_write(false);
            auto blend=Ref<RDPipelineColorBlendState>{}; blend.instantiate();
            auto attachment=Ref<RDPipelineColorBlendStateAttachment>{}; attachment.instantiate();
            attachment->set_enable_blend(false);
            attachment->set_write_r(true); attachment->set_write_g(true);
            attachment->set_write_b(true); attachment->set_write_a(true);
            auto attachments=TypedArray<RDPipelineColorBlendStateAttachment>{}; attachments.append(attachment);
            blend->set_attachments(attachments);
            context.ribbonDrawPipeline=device.render_pipeline_create(context.ribbonDrawShader,framebufferFormat,
                RenderingDevice::INVALID_ID,RenderingDevice::RENDER_PRIMITIVE_TRIANGLES,raster,multisample,depth,blend);
            context.ribbonDrawFormat=framebufferFormat;
        }
        if (!context.ribbonDrawPipeline.is_valid() || context.ribbonDrawFormat!=framebufferFormat)
        {
            return Result::NotReady;
        }
        auto bindings=TypedArray<RDUniform>{};
        const auto handles=std::array<RID,5>{state.owner->ribbonVertices,state.owner->ribbonState,
            state.owner->particleReceipt,state.owner->frameSelector,state.owner->ribbonGuard};
        for (auto index=0u;index<handles.size();++index)
        {
            bindings.append(storageUniform(index,handles[index]));
        }
        state.uniforms=device.uniform_set_create(bindings,context.ribbonDrawShader,0);
        auto push=PackedByteArray{};
        if (!state.uniforms.is_valid() || push.resize(112)!=OK)
        {
            return Result::NotReady;
        }
        push.fill(0);
        // Explicit diagnostic oblique orthographic camera, NOT an authored
        // transform fallback. x:[0,2], up projects BOTH Cross planes.
        putFloat(push.ptrw(),.8f); putFloat(push.ptrw()+20,.65f); putFloat(push.ptrw()+36,.45f);
        putFloat(push.ptrw()+48,-.8f); putFloat(push.ptrw()+56,.5f); putFloat(push.ptrw()+60,1);
        const auto words=std::array<std::uint32_t,12>{std::uint32_t(state.key.scope),std::uint32_t(state.key.scope>>32),
            std::uint32_t(state.key.nonce),std::uint32_t(state.key.nonce>>32),
            state.key.selector,state.key.capacity,state.key.planes,0,state.key.profile,state.key.trailPoints,0,0};
        for (auto index=0u;index<words.size();++index)
        {
            putWord(push.ptrw()+64+index*4,words[index]);
        }
        auto clear=PackedColorArray{}; clear.append(Color(0,0,0,0));
        const auto list=device.draw_list_begin(state.framebuffer,RenderingDevice::DRAW_CLEAR_COLOR_0,clear);
        if (list<0)
        {
            return Result::NotReady;
        }
        // RD render graph sees these SAME storage buffers as compute writes
        // then vertex reads; the Guard buffer is also the indirect command.
        // No CPU vertex/index upload or sampled particle-image substitute.
        device.draw_list_bind_render_pipeline(list,context.ribbonDrawPipeline);
        device.draw_list_bind_uniform_set(list,state.uniforms,0);
        device.draw_list_set_push_constant(list,push,112);
        if (state.key.planes==2 || state.key.profile || state.key.trailPoints)
        {
            device.draw_list_draw_indirect(list,false,state.owner->ribbonGuard,32,1,16);
        }
        else
        {
            device.draw_list_draw(list,false,1,state.key.capacity*6);
        }
        device.draw_list_end();
        state.submitted=true;
        return Result::Ok; // Command recording only, NOT GPU success/completion.
    };
    if (ribbonRasterTask(work)!=Result::Ok || stopping || !resources->physical.isCurrent() ||
        !resources->scope.isCurrent())
    {
        return fail(error,"GPU Ribbon raster preparation failed/revoked; candidate remains unselected",Result::NotReady);
    }
    output=std::move(consumer);
    return Result::Ok;
}

auto readSelectedRibbonRaster(const SelectedLease& lease, PackedByteArray& pixels, String& error) -> Result
{
    if (!Thread::is_main_thread() || stopping || !lease.isCurrent() || !lease.snapshot->ribbonRaster)
    {
        return fail(error,"GPU Ribbon raster lease is stale",Result::NotReady);
    }
    auto resources=lease.snapshot->ribbonRaster->resources;
    if (!resources || resources->owner!=lease.snapshot->owner || resources->host!=lease.snapshot->host ||
        resources->key.selector!=lease.snapshot->selector || resources->closed || !resources->submitted)
    {
        return fail(error,"GPU Ribbon raster/Host generation mismatch",Result::NotReady);
    }
    auto work=std::make_shared<RibbonRasterWork>(); work->resources=resources;
    work->task=[](RibbonRasterWork& task) -> Result
    {
        task.pixels=task.resources->context->device->texture_get_data(task.resources->target,0);
        return task.pixels.size()==128*128*4?Result::Ok:Result::NotReady;
    };
    if (ribbonRasterTask(work)!=Result::Ok || !lease.isCurrent())
    {
        return fail(error,"GPU Ribbon validation pixels unavailable/revoked",Result::NotReady);
    }
    pixels=std::move(work->pixels); // CPU pixels ONLY; no native handle escapes.
    return Result::Ok;
}

auto validateRibbonRasterForVerification(const std::shared_ptr<SelectedRibbonRaster>& raster,
    const std::array<std::uint32_t,9>& expected, std::array<std::uint32_t,9>& observed, String& error) -> Result
{
    // This is the explicit DEV oracle, not the renderer and not playback
    // acceptance. Only status is downloaded: no particle/mesh reconstruction.
    auto work=std::make_shared<RibbonRasterWork>();
    work->resources=raster->resources;
    work->receipt=expected;
    work->task=[](RibbonRasterWork& task) -> Result
    {
        const auto& state=*task.resources;
        auto& device=*state.context->device;
        const auto receipt=device.buffer_get_data(state.owner->particleReceipt);
        const auto selector=device.buffer_get_data(state.owner->frameSelector);
        const auto mesh=device.buffer_get_data(state.owner->ribbonState);
        const auto guard=device.buffer_get_data(state.owner->ribbonGuard);
        if (receipt.size()!=36 || selector.size()!=4 || mesh.size()!=80 ||
            word(selector.ptr())!=state.key.selector)
        {
            return Result::NotReady;
        }
        for (auto index=0u;index<task.receipt.size();++index)
        {
            if (word(receipt.ptr()+index*4)!=task.receipt[index])
            {
                return Result::NotReady;
            }
        }
        auto wire=gpu::OrderedRibbonWire::State{};
        for (auto index=0u;index<wire.size();++index)
        {
            wire[index]=word(mesh.ptr()+index*4);
        }
        if (!gpu::OrderedRibbonWire::matches(wire,task.receipt,state.key.selector,state.key.capacity,
            state.key.planes,state.key.profile,state.key.trailPoints))
        {
            return Result::NotReady;
        }
        if (state.key.planes==2 || state.key.profile || state.key.trailPoints)
        {
            auto args=gpu::OrderedRibbonWire::IndirectGuard{};
            if (guard.size()!=48)
            {
                return Result::NotReady;
            }
            for (auto index=0u;index<args.size();++index)
            {
                args[index]=word(guard.ptr()+index*4);
            }
            return gpu::OrderedRibbonWire::indirectGuardMatches(args,state.key,wire,task.receipt)?
                Result::Ok:Result::NotReady;
        }
        auto prefix=gpu::OrderedRibbonWire::Guard{};
        if (guard.size()!=32)
        {
            return Result::NotReady;
        }
        for (auto index=0u;index<prefix.size();++index)
        {
            prefix[index]=word(guard.ptr()+index*4);
        }
        return gpu::OrderedRibbonWire::guardMatches(prefix,state.key)?Result::Ok:Result::NotReady;
    };
    if (ribbonRasterTask(work)!=Result::Ok)
    {
        return fail(error,"GPU Ribbon validation receipt/mesh/Guard rejected",Result::NotReady);
    }
    observed=work->receipt;
    return Result::Ok;
}
