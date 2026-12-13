// Verification only (LIBERAFX_GODOT_TEST_HOOKS): the private offscreen spatial scene and its session.
#include "LiberaFxGodotGpuSpatial.h"

#ifdef LIBERAFX_GODOT_TEST_HOOKS
namespace liberafx::godot_adapter {

auto PackageGpuRenderer::Impl::spatialTask(const std::shared_ptr<SpatialWork>& work,
    std::function<Result(SpatialWork&)> task) -> Result
{
    const auto& resources = work->resources;
    if (!Thread::is_main_thread() || RenderingServer::get_singleton() != resources->server ||
        !resources->server)
    {
        return Result::NotReady;
    }
    // Unlike the legacy synchronous helper, no queued callback captures a
    // caller's stack. An unacknowledged task may finish later without UAF.
    if (!resources->context->queue->enqueue([work, task = std::move(task)]()
        {
            auto* server = RenderingServer::get_singleton();
            if (server && server == work->resources->server &&
                server->get_rendering_device() == work->resources->context->device)
            {
                try
                {
                    work->result = task(*work);
                }
                catch (...)
                {
                    work->result = Result::NotReady;
                }
            }
            work->done.store(true, std::memory_order_release);
        }))
    {
        return Result::NotReady;
    }
    resources->server->force_sync(); // CPU queue acknowledgement ONLY.
    return work->done.load(std::memory_order_acquire) ? work->result : Result::NotReady;
}

auto PackageGpuRenderer::Impl::closeSpatialAdmission(SpatialWork& work) -> Result
{
    auto& resources = *work.resources;
    if (resources.closed)
    {
        return Result::Ok;
    }
    auto& server = *resources.server;
    // No foreign viewport, duplicated wrapper, material alias or generated
    // producer can submit these handles: NONE have ever been exported.
    if (resources.viewport.is_valid())
    {
        server.viewport_set_update_mode(resources.viewport, RenderingServer::VIEWPORT_UPDATE_DISABLED);
        server.viewport_set_active(resources.viewport, false);
        server.viewport_set_scenario(resources.viewport, RID{});
        server.viewport_attach_camera(resources.viewport, RID{});
    }
    if (resources.instance.is_valid())
    {
        server.instance_set_visible(resources.instance, false);
        server.instance_set_scenario(resources.instance, RID{});
        server.instance_set_base(resources.instance, RID{});
        server.instance_geometry_set_material_override(resources.instance, RID{});
    }
    for (auto* handle : {&resources.instance, &resources.viewport, &resources.camera,
        &resources.scenario, &resources.environment})
    {
        if (handle->is_valid())
        {
            server.free_rid(*handle); // Render-thread removal, not queue_free.
            *handle = RID{};
        }
    }
    resources.closed = true; // No future native scene submission can name this cohort.
    return Result::Ok;
}

auto PackageGpuRenderer::Impl::closeSceneConsumers(const std::shared_ptr<SceneConsumerRegistry>& registry) -> Result
{
    if (!registry)
    {
        return Result::Ok;
    }
    registry->admission->close();
    auto result = Result::Ok;
    for (auto index = std::size_t{}; index < registry->used; ++index)
    {
        if (const auto consumer = registry->consumers[index].lock())
        {
            if (consumer->close() != Result::Ok)
            {
                result = Result::NotReady;
            }
        }
    }
    return result; // Closed admission/CPU ack is NOT GPU completion.
}

auto PackageGpuRenderer::Impl::prepareExclusiveSpatial(const std::shared_ptr<CommittedFrame>& frame, String& error,
    SceneAliasKind kind) -> Result
{
    const auto& version = godot::gdextension_interface::godot_version;
    if (kind != SceneAliasKind::ExclusiveNative || !Thread::is_main_thread() || stopping || !frame || !frame->owner ||
        !frame->host || !frame->host->isCurrent() || frame->host->terminal() || !frame->owner->privateSelectionFixture ||
        !gpu::captureGeneration(frame->admission).isCurrent() ||
        !gpu::captureGeneration(frame->owner->epoch).isCurrent() ||
        !frame->owner->sourceTicket.isCurrent() ||
        !frame->owner->selectedPresentation || frame->owner->material.is_null() ||
        frame->owner->capacity > 4096 || version.major != 4 || version.minor < 7 ||
        !version.status || std::strcmp(version.status, "stable") != 0)
    {
        return fail(error, "Exclusive selected spatial verification requires the frozen fixture and a stable Godot 4.7 or later",
            Result::NotReady);
    }
    if (!frame->scenes)
    {
        auto registry = std::make_shared<SceneConsumerRegistry>();
        registry->owner = frame->owner;
        registry->host = frame->host;
        registry->receipt = frame->receipt;
        registry->selector = frame->selector;
        frame->scenes = std::move(registry);
    }
    const auto& registry = frame->scenes;
    if (!gpu::captureGeneration(registry->admission).isCurrent() ||
        registry->used == registry->consumers.size() ||
        registry->owner != frame->owner || registry->host != frame->host ||
        registry->receipt != frame->receipt || registry->selector != frame->selector)
    {
        return fail(error, "Native alias is stale, foreign or exceeds its non-reusable registry", Result::NotReady);
    }
    auto consumer = std::make_shared<SelectedSpatialConsumer>();
    auto resources = std::make_shared<SpatialResources>();
    consumer->resources = resources;
    resources->context = shared_from_this();
    resources->owner = frame->owner;
    resources->host = frame->host;
    resources->registry = registry; // Keeps the common image/Host until ALL aliases retire.
    resources->aliasAdmission = gpu::captureGeneration(registry->admission);
    resources->server = RenderingServer::get_singleton();
    resources->retention = resources;
    registry->consumers[registry->used++] = consumer; // Register BEFORE any native allocation.
    auto quad = Ref<QuadMesh>{};
    quad.instantiate();
    quad->set_size(Vector2(2, 2));
    resources->mesh.instantiate();
    resources->mesh->set_mesh(quad);
    resources->mesh->set_transform_format(MultiMesh::TRANSFORM_3D);
    resources->mesh->set_instance_count(frame->owner->capacity);
    for (auto index = 0u; index < frame->owner->capacity; ++index)
    {
        resources->mesh->set_instance_transform(index, Transform3D{});
    }
    resources->mesh->set_visible_instance_count(frame->owner->capacity);
    auto work = std::make_shared<SpatialWork>();
    work->resources = resources;
    const auto result = spatialTask(work, [](SpatialWork& task) -> Result
    {
        auto& state = *task.resources;
        if (!state.aliasAdmission.isCurrent() || !state.host->isCurrent() || !state.owner->sourceTicket.isCurrent())
        {
            return Result::NotReady;
        }
        auto& server = *state.server;
        state.scenario = server.scenario_create();
        state.viewport = server.viewport_create();
        state.camera = server.camera_create();
        state.instance = server.instance_create();
        state.environment = server.environment_create();
        if (!state.scenario.is_valid() || !state.viewport.is_valid() || !state.camera.is_valid() ||
            !state.instance.is_valid() || !state.environment.is_valid())
        {
            return Result::NotReady;
        }
        server.environment_set_background(state.environment, RenderingServer::ENV_BG_COLOR);
        server.environment_set_bg_color(state.environment, Color(0, 0, 0, 1));
        server.scenario_set_environment(state.scenario, state.environment);
        server.camera_set_orthogonal(state.camera, 16, 0.1f, 100);
        server.camera_set_transform(state.camera, Transform3D(Basis{}, Vector3(0, 0, 5)));
        server.instance_set_base(state.instance, state.mesh->get_rid());
        server.instance_set_scenario(state.instance, state.scenario);
        server.instance_geometry_set_material_override(state.instance, state.owner->material->get_rid());
        server.instance_set_ignore_culling(state.instance, true);
        server.instance_set_visible(state.instance, true);
        server.viewport_set_size(state.viewport, 64, 64);
        server.viewport_set_clear_mode(state.viewport, RenderingServer::VIEWPORT_CLEAR_ALWAYS);
        server.viewport_set_scenario(state.viewport, state.scenario);
        server.viewport_attach_camera(state.viewport, state.camera);
        if (!state.aliasAdmission.isCurrent() || !state.host->isCurrent() || !state.owner->sourceTicket.isCurrent())
        {
            return Result::NotReady;
        }
        // Never attach to a screen/foreign viewport. Rendering is candidate
        // work until the single CommittedFrame pointer exchange publishes it.
        server.viewport_set_update_mode(state.viewport, RenderingServer::VIEWPORT_UPDATE_ALWAYS);
        server.viewport_set_active(state.viewport, true);
        state.counted = true;
        ++state.context->spatialConsumersCreated;
        return Result::Ok;
    });
    if (result != Result::Ok)
    {
        return fail(error, "Exclusive native spatial scene preparation failed", result);
    }
    frame->spatial = std::move(consumer);
    return Result::Ok;
}

auto PackageGpuRenderer::Impl::readSelectedSpatial(const SelectedLease& lease, Dictionary& fields, String& error) -> Result
{
    if (!lease.isCurrent() || !lease.snapshot->spatial)
    {
        return fail(error, "Selected spatial lease is stale or unattached", Result::NotReady);
    }
    // Real simulation receipt/header and scene come from ONE selected frame.
    auto particles = PackedByteArray{}, image = PackedByteArray{};
    auto output = RID{};
    const auto checked = readSelected(lease, particles, image, output, error);
    if (checked != Result::Ok)
    {
        return checked;
    }
    auto work = std::make_shared<SpatialWork>();
    work->resources = lease.snapshot->spatial->resources;
    const auto result = spatialTask(work, [](SpatialWork& task) -> Result
    {
        auto& state = *task.resources;
        if (state.closed || !state.host->isCurrent() || !state.owner->sourceTicket.isCurrent())
        {
            return Result::NotReady;
        }
        task.draws = state.server->viewport_get_render_info(state.viewport,
            RenderingServer::VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RenderingServer::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME);
        if (task.draws <= 0)
        {
            return Result::NotReady; // A prepared/queued scene is not a drawn frame.
        }
        const auto texture = state.server->viewport_get_texture(state.viewport);
        auto pixels = state.server->texture_2d_get(texture);
        if (pixels.is_null() || pixels->get_width() != 64 || pixels->get_height() != 64)
        {
            return Result::NotReady;
        }
        pixels->convert(Image::FORMAT_RGBA8);
        task.pixels = pixels->get_data(); // CPU pixels only; no native texture alias.
        return task.pixels.size() == 64 * 64 * 4 ? Result::Ok : Result::NotReady;
    });
    if (result != Result::Ok || !lease.isCurrent())
    {
        return fail(error, "Selected spatial frame not drawn, readback failed or admission revoked", Result::NotReady);
    }
    fields["spatial_rgba"] = work->pixels;
    fields["spatial_draw_calls"] = work->draws;
    fields["spatial_selector"] = std::int64_t(lease.snapshot->selector);
    fields["spatial_elapsed"] = lease.snapshot->host->clock().effectTime;
    fields["spatial_cursor"] = std::int64_t(lease.snapshot->cpuFrame.cursor);
    const auto hostStamp = lease.snapshot->host->stamp();
    fields["spatial_host_generation"] = std::int64_t(hostStamp.generation);
    fields["spatial_host_revision"] = std::int64_t(hostStamp.revision);
    fields["spatial_host_input_revision"] = std::int64_t(hostStamp.inputRevision);
    fields["spatial_host_pending_events"] = std::int64_t(lease.snapshot->host->pendingEvents());
    return Result::Ok;
}

auto PackageGpuRenderer::testSelectedSpatial(std::uint32_t operation,
    Dictionary& fields, String& error) -> Result
{
    if (!Thread::is_main_thread() || !impl_ || impl_->stopping || operation > 22)
    {
        return fail(error, "Private spatial verification requires the live owning main thread", Result::InvalidArgument);
    }
    auto claimedHost = gpu::VerificationHostFrame::Frame{};
    try
    {
        if (!spatialControl_)
        {
            spatialControl_ = std::make_shared<SpatialControl>();
            spatialControl_->context = impl_;
        }
        // After native work starts, use ONLY these heap owners, never this:
        // queue draining can invoke callbacks that destroy the controller.
        // Operation 13 intentionally recurses synchronously before native work.
        const auto control = spatialControl_;
        const auto context = control->context;
        if (control->busy || control->cancelled)
        {
            return Result::Busy;
        }
        auto guard = SpatialCallGuard{[control]()
        {
            if (control->cancelled)
            {
                control->session.reset();
            }
            control->busy = false;
        }};
        control->busy = true;
        if (operation == 0 || operation == 20) // Explicit fixtures, never authored substitution.
        {
            if (control->session)
            {
                return Result::Busy;
            }
            auto candidate = std::make_unique<SpatialVerification>();
            auto result = context->createSelectedFixture(candidate->selected, error, operation == 20);
            if (result != Result::Ok)
            {
                return result;
            }
            auto inputs = candidate->selected->cpuFrame;
            inputs.pendingBurst = 1;
            inputs.lastBurstCounter = 7;
            inputs.emissionSeconds = 0.125;
            inputs.emitterTransform[12] = 3;
            auto proposal = Impl::FrameProposal{};
            result = context->stageFromExpectedSource(candidate->selected, inputs, proposal, 1, 0.125, error);
            if (result == Result::Ok)
            {
                result = context->commitSelected(candidate->selected, proposal, error, true);
            }
            if (result != Result::Ok)
            {
                return result;
            }
            if (control->cancelled)
            {
                return Result::NotReady;
            }
            control->session = std::move(candidate);
        }
        else if (operation == 7) // Reset; also exercises teardown without explicit cancel.
        {
            control->session.reset();
        }
        else
        {
            if (!control->session)
            {
                return Result::NotReady;
            }
            auto& session = *control->session;
            if (operation == 4) // Release an old CPU consumer after replacement/stop.
            {
                session.held = {};
            }
            else if (operation == 11)
            {
                session.alias.reset();
            }
            else if (operation == 13)
            {
                // Intentional synchronous recursion BEFORE native work. This
                // tests the real entry point, not just the value of busy.
                auto nested = Dictionary{};
                auto nestedError = String{};
                if (testSelectedSpatial(2, nested, nestedError) != Result::Busy)
                {
                    return Result::NotReady;
                }
                fields["spatial_reentry_rejected"] = true;
            }
            else if (operation == 6) // Logical stop closes native admission, even while leased.
            {
                const auto cancelled = session.cancel();
                if (cancelled != Result::Ok)
                {
                    return fail(error, "Native spatial admission closure could not be acknowledged", cancelled);
                }
            }
            else
            {
                if (!session.selected)
                {
                    return Result::NotReady;
                }
                if (session.selected->host->terminal() && operation != 15 && operation != 16 && operation != 17)
                {
                    return Result::NotReady; // No particle/presentation consumer of a terminal cohort.
                }
                if (operation == 19)
                {
                    const auto lease = context->acquireSelected(session.selected);
                    if (!lease.isCurrent() || !lease.snapshot->topology)
                    {
                        return Result::NotReady;
                    }
                    auto copy = gpu::VerificationTopologyFrame::RibbonCopy{};
                    const auto result = lease.snapshot->topology->copyRibbon(copy);
                    if (result != Result::Ok)
                    {
                        return fail(error, "Actual topology cannot form Ribbon geometry", result);
                    }
                    auto vertices = PackedByteArray{}, indices = PackedByteArray{};
                    if (vertices.resize(copy.vertices.size() * sizeof(LiberaSpriteVertex)) != OK ||
                        indices.resize(copy.indices.size() * sizeof(std::uint32_t)) != OK)
                    {
                        return Result::InsufficientWork;
                    }
                    if (!copy.vertices.empty())
                    {
                        std::memcpy(vertices.ptrw(), copy.vertices.data(), copy.vertices.size() * sizeof(LiberaSpriteVertex));
                    }
                    if (!copy.indices.empty())
                    {
                        std::memcpy(indices.ptrw(), copy.indices.data(), copy.indices.size() * sizeof(std::uint32_t));
                    }
                    fields["gpu_ribbon_vertices"] = vertices;
                    fields["gpu_ribbon_indices"] = indices;
                    fields["gpu_ribbon_copy_is_gpu_completion"] = false;
                }
                else if (operation == 15) // Owned copy from the CURRENT real Host batch.
                {
                    auto event = SpawnableHostEvent{};
                    auto cursor = gpu::VerificationEventCursor{};
                    const auto result = session.selected->host->claimEvent(cursor, event);
                    if (result != Result::Ok)
                    {
                        return result;
                    }
                    claimedHost = session.selected->host;
                    session.eventCursor = cursor;
                    session.hasEventCursor = true;
                    fields["host_event_kind"] = std::int64_t(event.kind);
                    fields["host_event_sequence"] = std::int64_t(cursor.sequence);
                    fields["host_event_time"] = event.time;
                    fields["host_event_instance"] = std::int64_t(event.instanceId);
                }
                else if (operation == 16 || operation == 17)
                {
                    if (!session.hasEventCursor)
                    {
                        return Result::NotReady;
                    }
                    auto cursor = session.eventCursor;
                    if (operation == 17)
                    {
                        ++cursor.sequence; // Wrong ACK against a REAL in-flight batch.
                    }
                    const auto result = session.selected->host->acknowledgeEvent(cursor);
                    if (result != Result::Ok)
                    {
                        return result;
                    }
                }
                else if (operation == 14 || operation == 18)
                {
                    const auto before = session.selected;
                    auto proposal = Impl::FrameProposal{};
                    auto result = context->stageFromExpectedSource(before, before->cpuFrame,
                        proposal, before->elapsed, 0, error, operation == 18, true);
                    if (result == Result::Ok)
                    {
                        result = context->commitSelected(session.selected, proposal, error, true);
                    }
                    if (operation == 18)
                    {
                        if (result != Result::NotReady || session.selected != before || before->host->pendingEvents() != 0)
                        {
                            return Result::NotReady;
                        }
                        error = String{};
                        fields["host_force_abort_preserved_source"] = true;
                    }
                    else if (result != Result::Ok)
                    {
                        return result;
                    }
                    else
                    {
                        // Older held/alias cohorts may predate `before`.
                        // They too must lose native submission admission.
                        auto detached = true;
                        try
                        {
                            for (const auto& retired : {session.held.snapshot, session.alias})
                            {
                                if (retired && Impl::closeSceneConsumers(retired->scenes) != Result::Ok)
                                {
                                    detached = false;
                                }
                            }
                        }
                        catch (...)
                        {
                            detached = false;
                        }
                        if (!detached || !session.selected->host->isCurrent())
                        {
                            session.revoke();
                            return fail(error, "Terminal publication isolated after old alias detach failure; no rollback",
                                Result::NotReady);
                        }
                    }
                }
                else if (operation == 1 || operation == 21 || operation == 22)
                {
                    auto proposal = Impl::FrameProposal{};
                    const auto delta = operation == 22 ? 0.25 : 0.125;
                    const auto elapsed = session.selected->elapsed + delta;
                    auto result = context->stageFromExpectedSource(session.selected, session.selected->cpuFrame,
                        proposal, elapsed, delta, error, false, false, operation == 21);
                    if (result == Result::Ok)
                    {
                        result = context->commitSelected(session.selected, proposal, error, true);
                    }
                    if (result != Result::Ok)
                    {
                        return result;
                    }
                }
                else if (operation == 2) // Actual spatial pixels + matching simulation/Host generation.
                {
                    const auto lease = context->acquireSelected(session.selected);
                    const auto read = context->readSelectedSpatial(lease, fields, error);
                    if (read != Result::Ok)
                    {
                        return read;
                    }
                }
                else if (operation == 3) // Hold one additional immutable whole-generation consumer.
                {
                    if (session.held.snapshot)
                    {
                        return Result::Busy;
                    }
                    session.held = context->acquireSelected(session.selected);
                    if (!session.held.isCurrent())
                    {
                        return Result::NotReady;
                    }
                }
                else if (operation == 5) // Failure generated by REAL GPU seal, not a CPU receipt copy.
                {
                    auto proposal = Impl::FrameProposal{};
                    const auto expected = session.selected;
                    const auto created = context->spatialConsumersCreated.load(std::memory_order_acquire);
                    auto result = context->stageFromExpectedSource(expected, expected->cpuFrame, proposal,
                        expected->elapsed + 0.125, 0.125, error, true);
                    if (result != Result::Ok)
                    {
                        return result;
                    }
                    const auto observed = context->runOnRenderThread([&]() -> Result
                    {
                        const auto receipt = context->device->buffer_get_data(proposal.candidate->particleReceipt);
                        const auto selector = context->device->buffer_get_data(proposal.candidate->frameSelector);
                        return receipt.size() == 36 && word(receipt.ptr()) != 1 &&
                            selector.size() == 4 && word(selector.ptr()) == 0 ? Result::Ok : Result::NotReady;
                    }, error);
                    result = context->commitSelected(session.selected, proposal, error, true);
                    if (observed != Result::Ok || result != Result::NotReady || session.selected != expected ||
                        context->spatialConsumersCreated.load(std::memory_order_acquire) != created)
                    {
                        return fail(error, "Real GPU rejection did not preserve the selected scene/VM", Result::NotReady);
                    }
                    error = String{};
                    fields["spatial_gpu_reject_observed"] = true;
                }
                else if (operation == 8) // Abort AFTER actual native scene activation, before publication.
                {
                    const auto expected = session.selected;
                    const auto created = context->spatialConsumersCreated.load(std::memory_order_acquire);
                    const auto completed = context->spatialConsumersCompleted.load(std::memory_order_acquire);
                    auto proposal = Impl::FrameProposal{};
                    auto result = context->stageFromExpectedSource(expected, expected->cpuFrame, proposal,
                        expected->elapsed + 0.125, 0.125, error);
                    if (result != Result::Ok)
                    {
                        return result;
                    }
                    result = context->commitSelected(session.selected, proposal, error, true, true);
                    if (result != Result::NotReady || session.selected != expected ||
                        context->spatialConsumersCreated.load(std::memory_order_acquire) != created + 1 ||
                        context->spatialConsumersCompleted.load(std::memory_order_acquire) != completed + 1)
                    {
                        return fail(error, "Prepared spatial abort failed to retire only the candidate", Result::NotReady);
                    }
                    error = String{};
                    fields["spatial_prepared_abort_observed"] = true;
                }
                else if (operation == 9) // Registered material/image alias, still no native handle export.
                {
                    if (session.alias)
                    {
                        return Result::Busy;
                    }
                    auto alias = std::make_shared<Impl::CommittedFrame>(*session.selected);
                    alias->spatial.reset();
                    const auto prepared = context->prepareExclusiveSpatial(alias, error);
                    if (prepared != Result::Ok)
                    {
                        return prepared;
                    }
                    if (control->cancelled)
                    {
                        return Result::NotReady;
                    }
                    session.alias = std::move(alias);
                }
                else if (operation == 10)
                {
                    const auto lease = context->acquireSelected(session.alias);
                    const auto read = context->readSelectedSpatial(lease, fields, error);
                    if (read != Result::Ok)
                    {
                        return read;
                    }
                }
                else if (operation == 12) // Arbitrary SceneTree/resource escape and forged provenance.
                {
                    const auto created = context->spatialConsumersCreated.load(std::memory_order_acquire);
                    const auto slots = session.selected->scenes->used;
                    auto external = std::make_shared<Impl::CommittedFrame>(*session.selected);
                    external->spatial.reset();
                    if (context->prepareExclusiveSpatial(external, error,
                            Impl::SceneAliasKind::ExternalNodeOrResource) != Result::NotReady)
                    {
                        return Result::NotReady;
                    }
                    external->selector ^= 1u;
                    if (context->prepareExclusiveSpatial(external, error) != Result::NotReady ||
                        context->spatialConsumersCreated.load(std::memory_order_acquire) != created ||
                        session.selected->scenes->used != slots)
                    {
                        return Result::NotReady;
                    }
                    error = String{};
                    fields["spatial_untracked_alias_rejected"] = true;
                }
            }
        }
        if (control->cancelled)
        {
            return Result::NotReady;
        }
        const auto completed = context->spatialConsumersCompleted.load(std::memory_order_acquire);
        const auto created = context->spatialConsumersCreated.load(std::memory_order_acquire);
        fields["spatial_consumers_created"] = std::int64_t(created);
        fields["spatial_consumers_completed"] = std::int64_t(completed);
        fields["spatial_consumers_pending"] = std::int64_t(created - completed);
        fields["spatial_retirements_unproved"] = std::int64_t(context->spatialRetirementsUnproved.load(std::memory_order_acquire));
        fields["spatial_exclusive_offscreen_only"] = true;
        fields["spatial_scene_node_attachment_supported"] = false;
        fields["spatial_held_current"] = control->session && control->session->held.isCurrent();
        fields["spatial_alias_current"] = control->session && context->acquireSelected(control->session->alias).isCurrent();
        if (control->session && control->session->selected)
        {
            fields["host_terminal"] = control->session->selected->host->terminal();
            fields["host_pending_events_live"] = std::int64_t(control->session->selected->host->pendingEvents());
            fields["host_event_ack_is_gpu_completion"] = false;
            if (control->session->selected->topology)
            {
                fields["gpu_topology_nodes"] = std::int64_t(control->session->selected->topology->nodeCount());
                fields["gpu_topology_edges"] = std::int64_t(control->session->selected->topology->edgeCount());
            }
        }
        return Result::Ok;
    }
    catch (const std::bad_alloc&)
    {
        if (claimedHost)
        {
            claimedHost->cancelScope(); // Ambiguous copy-out is terminal, never redelivered.
        }
        return fail(error, "Private spatial preparation ran out of work storage", Result::InsufficientWork);
    }
    catch (...)
    {
        if (claimedHost)
        {
            claimedHost->cancelScope();
        }
        return fail(error, "Private spatial operation failed; any in-flight delivery was isolated", Result::NotReady);
    }
}

} // namespace liberafx::godot_adapter
#endif
