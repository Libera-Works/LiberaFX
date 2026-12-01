// Included inside Impl, TEST_HOOKS only. This is a REAL native 3D scene, but
// exclusively offscreen. No SceneTree node, RID, resource or native texture
// escapes. Ordinary attachEmitter remains forbidden for selected generations.
enum class SceneAliasKind { ExclusiveNative, ExternalNodeOrResource };

struct SceneConsumerRegistry final {
    std::shared_ptr<const Emitter> owner;
    gpu::VerificationHostFrame::Frame host;
    std::array<std::uint32_t, 9> receipt{};
    std::uint32_t selector = 0;
    std::shared_ptr<gpu::GenerationEpoch> admission = std::make_shared<gpu::GenerationEpoch>();
    // Monotonic slots: expiry is NOT a native GPU-completion proof and must
    // never permit a quarantined slot to be reused. No allocation on close.
    std::array<std::weak_ptr<SelectedSpatialConsumer>, 4> consumers{};
    std::size_t used = 0;
};

struct SpatialResources final {
    std::shared_ptr<Impl> context;
    std::shared_ptr<const Emitter> owner;
    gpu::VerificationHostFrame::Frame host;
    std::shared_ptr<SceneConsumerRegistry> registry;
    gpu::GenerationTicket aliasAdmission;
    RenderingServer* server = nullptr;
    Ref<MultiMesh> mesh;
    RID viewport, scenario, instance, camera, environment;
    bool closed = false, completed = false, counted = false;
    // Installed BEFORE native allocation. Removed only on acknowledged GPU
    // completion, on the main thread. Failure deliberately quarantines the
    // WHOLE cohort, not just its RIDs or an already-dangling callback context.
    std::shared_ptr<SpatialResources> retention;
};

struct SpatialWork final {
    std::shared_ptr<SpatialResources> resources;
    Result result = Result::NotReady;
    std::atomic<bool> done{false};
    PackedByteArray pixels;
    std::int32_t draws = 0;
};

static auto spatialTask(const std::shared_ptr<SpatialWork>& work,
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

static auto closeSpatialAdmission(SpatialWork& work) -> Result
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

struct SelectedSpatialConsumer final {
    std::shared_ptr<SpatialResources> resources;

    auto close() -> Result
    {
        auto work = std::make_shared<SpatialWork>();
        work->resources = resources;
        return spatialTask(work, closeSpatialAdmission);
    }

    ~SelectedSpatialConsumer()
    {
        if (!resources)
        {
            return;
        }
        try
        {
            auto work = std::make_shared<SpatialWork>();
            work->resources = resources;
            const auto result = spatialTask(work, [](SpatialWork& task) -> Result
            {
                auto& state = *task.resources;
                if (closeSpatialAdmission(task) != Result::Ok)
                {
                    return Result::NotReady;
                }
                // Godot 4.7-stable: _flush_and_stall_for_all_frames submits
                // current commands AND waits previous/current driver fences.
                // It follows final instance/viewport removal on the SAME
                // render thread, not merely a frame_post_draw notification.
                const auto proof = state.context->device->buffer_get_data(state.owner->particles, 0, 4);
                if (proof.size() != 4)
                {
                    return Result::NotReady;
                }
                state.completed = true;
                if (state.counted)
                {
                    ++state.context->spatialConsumersCompleted;
                }
                return Result::Ok;
            });
            if (result == Result::Ok)
            {
                resources->retention.reset(); // Main-thread final resource/Host release.
                return;
            }
        }
        catch (...)
        {
            // Allocation/queue failure must not unpin native material/mesh,
            // sampled particle image, Host or the Impl callback target.
        }
        ++resources->context->spatialRetirementsUnproved;
        UtilityFunctions::push_error("Private Godot spatial retirement unproved; complete cohort quarantined");
    }
};

static auto closeSceneConsumers(const std::shared_ptr<SceneConsumerRegistry>& registry) -> Result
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

auto prepareExclusiveSpatial(const std::shared_ptr<CommittedFrame>& frame, String& error,
    SceneAliasKind kind = SceneAliasKind::ExclusiveNative) -> Result
{
    const auto& version = godot::gdextension_interface::godot_version;
    if (kind != SceneAliasKind::ExclusiveNative || !Thread::is_main_thread() || stopping || !frame || !frame->owner ||
        !frame->host || !frame->host->isCurrent() || frame->host->terminal() || !frame->owner->privateSelectionFixture ||
        frame->gpuRibbon || // No GPU Ribbon -> particle-image raster fallback.
        !gpu::captureGeneration(frame->admission).isCurrent() ||
        !gpu::captureGeneration(frame->owner->epoch).isCurrent() ||
        !frame->owner->sourceTicket.isCurrent() ||
        !frame->owner->selectedPresentation || frame->owner->material.is_null() ||
        frame->owner->capacity > 4096 || version.major != 4 || version.minor != 7 || version.patch != 0 ||
        !version.status || std::strcmp(version.status, "stable") != 0)
    {
        return fail(error, "Exclusive selected spatial verification requires the frozen fixture and Godot 4.7-stable",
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

auto readSelectedSpatial(const SelectedLease& lease, Dictionary& fields, String& error) -> Result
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
