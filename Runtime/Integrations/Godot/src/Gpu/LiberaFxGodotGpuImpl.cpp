#include "LiberaFxGodotGpuImpl.h"

namespace liberafx::godot_adapter {

void PackageGpuRenderer::Impl::releaseResources(EmitterResources& emitter)
{
    if (auto* node = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(emitter.visualId))) {
        node->hide();
        node->queue_free();
    }
    emitter.visualId = 0;
    releaseViewVariants(emitter); // #249 their nodes now, device resources below
    detachTopologies(emitter.topologies);
    detachMetaball(emitter.metaballSurface);
    releaseGpuDecals(emitter.decals.get());
    if (emitter.outputTexture.is_valid())
    {
        emitter.outputTexture->set_texture_rd_rid(RID{});
    }
    if (!device)
    {
        return;
    }
    auto error = String{};
    const auto result = runOnRenderThread([&]() {
        if (!emitter.privateValidation && emitter.particleReceipt.is_valid())
        {
            // Production generation retirement is not supported.
            return Result::NotReady;
        }
        const auto frozenWitness = std::find_if(emitter.frozenFlowMaps.begin(), emitter.frozenFlowMaps.end(),
            [](const RID& texture) { return texture.is_valid(); });
        if (emitter.privateValidation && (emitter.particles.is_valid() || frozenWitness != emitter.frozenFlowMaps.end()))
        {
#ifdef LIBERAFX_GODOT_TEST_HOOKS
            // Godot 4.7 buffer_get_data calls _flush_and_stall_for_all_frames,
            // including real driver fence waits. NOT force_sync or an
            // independent asynchronous sentinel. No new CPU consumers may
            // exist here: the final main-thread owner/lease is closing.
            // A frozen FlowMap can precede particle allocation; it is also
            // a real witness for uploads during partial setup failure.
            const auto completed = emitter.particles.is_valid() ? device->buffer_get_data(emitter.particles, 0, 4)
                : device->texture_get_data(*frozenWitness, 0);
            if (completed.size() < 4)
            {
                // Fail closed: leave native RIDs allocated, no reuse.
                return Result::NotReady;
            }
            ++strictRetirementsCompleted;
#else
            // A production generation must supply asynchronous completion;
            // never promote the validation-only blocking drain to playback.
            return Result::NotReady;
#endif
        }
        if (emitter.receiptUniforms.is_valid() && device->uniform_set_is_valid(emitter.receiptUniforms))
        {
            device->free_rid(emitter.receiptUniforms);
        }
        emitter.receiptUniforms = RID{};
        releaseTopologies(*device, emitter.topologies);
        releaseMetaball(*device, emitter.metaballSurface);
        releaseConstraints(*device, emitter.constraintSolver);
        releaseFieldReadback(*device, emitter.fieldReadback);
        releaseParticleFields(*device, emitter.particleGathers);
        releasePointSetPublishes(*device, emitter.pointSetSnapshots);
        for (auto* resource : {&emitter.identityIds, &emitter.expectedBirths, &emitter.particleReceipt,
            &emitter.emptyIdentity, &emitter.emptyReceipt, &emitter.frameSelector})
        {
            if (resource->is_valid())
            {
                device->free_rid(*resource);
                *resource = RID{};
            }
        }
        // Godot frees a uniform set with any resource it references: free only live sets.
        for (auto& kernel : emitter.kernelResources) {
            if (kernel.uniforms.is_valid() && device->uniform_set_is_valid(kernel.uniforms)) {
                device->free_rid(kernel.uniforms);
            }
            kernel.uniforms = RID{};
            if (kernel.storage.is_valid()) {
                device->free_rid(kernel.storage);
                kernel.storage = RID{};
            }
            kernel.packetBytes = 0;
        }
        if (emitter.publishUniforms.is_valid() && device->uniform_set_is_valid(emitter.publishUniforms))
        {
            device->free_rid(emitter.publishUniforms);
            }
        emitter.publishUniforms = RID{};
        if (emitter.renderUniforms.is_valid() && device->uniform_set_is_valid(emitter.renderUniforms))
        {
            device->free_rid(emitter.renderUniforms);
        }
        emitter.renderUniforms = RID{};
        freeViewVariants(*device, emitter);
        // The model uniform set references the MultiMesh buffer: free it before the MultiMesh goes.
        if (emitter.modelUniforms.is_valid() && device->uniform_set_is_valid(emitter.modelUniforms))
        {
            device->free_rid(emitter.modelUniforms);
        }
        emitter.modelUniforms = RID{};
        releaseLive(*device, emitter.live); // #295
        releaseParticleSort(*device, emitter.particleSort); // after the instance sets that bind its buffers
        for (auto* set : {&emitter.spriteChannelUniforms})
        {
            if (set->is_valid() && device->uniform_set_is_valid(*set)) device->free_rid(*set);
            *set = RID{};
        }
        if (emitter.spriteChannelTexture.is_valid()) emitter.spriteChannelTexture->set_texture_rd_rid(RID{});
        if (emitter.renderOutputTexture.is_valid())
        {
            emitter.renderOutputTexture->set_texture_rd_rid(RID{});
        }
        for (auto* resource : {&emitter.renderStorage, &emitter.renderRegisters,
            &emitter.renderOutputs, &emitter.renderParameters, &emitter.renderOutput, &emitter.registers,
            &emitter.modelParameters, &emitter.spriteTimeline, &emitter.spriteCustom, &emitter.spriteChannels})
        {
            if (resource->is_valid())
            {
                device->free_rid(*resource);
                *resource = RID{};
            }
        }
        if (emitter.pooled()) gpu_runtime_detail::releaseGpuPoolSlot(*device, emitter); // #278: the chunk's, not ours
        if (emitter.particles.is_valid())
        {
            device->free_rid(emitter.particles);
            emitter.particles = RID{};
        }
        for (auto* blend : {&emitter.previousParticles, &emitter.drawnParticles, &emitter.drawnCustom}) // #250, #278
        {
            if (blend->is_valid()) device->free_rid(*blend);
            *blend = RID{};
        }
        emitter.previousValid = false;
        if (emitter.fieldMappingStorage.is_valid())
        {
            device->free_rid(emitter.fieldMappingStorage);
            emitter.fieldMappingStorage = RID{};
        }
        if (emitter.events.is_valid())
        {
            device->free_rid(emitter.events);
            emitter.events = RID{};
        }
        if (emitter.prepareSpawnUniforms.is_valid() && device->uniform_set_is_valid(emitter.prepareSpawnUniforms))
            device->free_rid(emitter.prepareSpawnUniforms);
        emitter.prepareSpawnUniforms = RID{};
        if (emitter.spawnState.is_valid())
        {
            device->free_rid(emitter.spawnState);
            emitter.spawnState = RID{};
        }
        if (emitter.worldFields.is_valid())
        {
            device->free_rid(emitter.worldFields);
            emitter.worldFields = RID{};
        }
        emitter.worldFieldCapacity = 0;
        if (emitter.customStorage.is_valid())
        {
            device->free_rid(emitter.customStorage);
            emitter.customStorage = RID{};
        }
        for (auto& texture : emitter.frozenFlowMaps)
        {
            if (texture.is_valid())
            {
                device->free_rid(texture);
                texture = RID{};
            }
        }
        if (emitter.executionTrace.is_valid())
        {
            device->free_rid(emitter.executionTrace);
            emitter.executionTrace = RID{};
        }
        emitter.executionPasses = 0;
        if (emitter.output.is_valid())
        {
            device->free_rid(emitter.output);
            emitter.output = RID{};
        }
        return Result::Ok;
    }, error);
    if (result != Result::Ok)
    {
        // Never call a stale/global device from this thread on shutdown.
        UtilityFunctions::push_error("Godot GPU emitter cleanup could not reach the render thread: ", error);
    }
    emitter.flowMaps = {}; // Borrowed normal inputs OR the just-freed private snapshots.
    emitter.fieldMappingData = PackedByteArray{};
    emitter.outputTexture.unref();
    emitter.material.unref();
    emitter.multiMesh.unref();
    emitter.spriteChannelTexture.unref();
    emitter.renderOutputTexture.unref();
    emitter.topologies.clear();
}

auto PackageGpuRenderer::Impl::handOffFieldSources(SpawnableHost& host, String& error) -> Result
{
    auto seen = std::unordered_set<std::uint32_t>{};
    // GPU particle systems and Fluid 3D volumes (Collect) hand points over the same way.
    auto items = volumes ? volumes->fieldSources() : std::vector<Fluid3DFieldSource>{};
    for (auto& emitter : emitters)
        if (emitter.fieldReadback)
            items.push_back({fieldSourceId(emitter.containerId, emitter.instanceId, emitter.nodeId), &emitter.fieldSource.tags,
                emitter.fieldReadback, emitter.renderRows.data() + 16});
    for (auto& item : items)
    {
        const auto source = item.id;
        seen.insert(source);
        auto tags = std::vector<const char*>{};
        for (const auto& tag : *item.tags) tags.push_back(tag.c_str());
        auto points = std::vector<double>{};
        auto ids = std::vector<std::uint64_t>{};
        auto latency = 0;
        const auto registered = fieldSources.count(source) != 0;
        const auto collected = registered && host.gpuFieldSourceCollected(source);
        item.readback->enabled.store(collected);
        const auto fresh = item.readback->consume(points, ids, latency);
        // Points arrive a few frames late; nobody collecting clears them.
        if (!registered || (fresh && collected) || (!collected && fieldSourcesWithPoints.count(source) != 0))
        {
            if (!collected)
            {
                points.clear();
                ids.clear();
            }
            if (host.setGpuFieldSource(source, tags.data(), tags.size(), points.data(), ids.data(), ids.size()) != Result::Ok)
                return fail(error, "Cannot hand GPU particles to the World Field", Result::NotReady);
            fieldSources.insert(source);
            if (ids.empty()) fieldSourcesWithPoints.erase(source);
            else fieldSourcesWithPoints.insert(source);
        }
        // #92: a GPU system's points are in its simulation space; its Draw Matrix places them in effect world.
        auto draw = std::array<double, 16>{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        if (item.drawRows)
            for (auto index = 0; index < 16; ++index) draw[index] = item.drawRows[index];
        if (host.setGpuFieldSourceDrawMatrix(source, draw.data()) != Result::Ok)
            return fail(error, "Cannot place GPU particles in the World Field", Result::NotReady);
    }
    for (auto item = fieldSources.begin(); item != fieldSources.end();)
    {
        if (seen.count(*item) != 0)
        {
            ++item;
            continue;
        }
        host.setGpuFieldSource(*item, nullptr, 0, nullptr, nullptr, 0); // the system's instance is gone
        fieldSourcesWithPoints.erase(*item);
        item = fieldSources.erase(item);
    }
    // Particle Field (#120): each GPU system's gathered grids, a few frames late.
    auto particleItems = std::vector<ParticleFieldHandOffItem>{};
    for (auto& emitter : emitters)
        for (const auto& gather : emitter.particleGathers)
            particleItems.push_back({particleFieldSourceId(emitter.containerId, emitter.instanceId, emitter.nodeId, gather->config.field), gather});
    if (const auto particles = particleFieldHandOff.handOff(host, particleItems, error); particles != Result::Ok) return particles;
    // Fluid Field (field-kinds.md §7.1): each tagged fluid's newest coarse grid.
    auto fluidItems = fluids ? fluids->fluidFieldSources() : std::vector<FluidFieldSource>{};
    if (volumes)
        for (auto& item : volumes->fluidFieldSources()) fluidItems.push_back(std::move(item));
    if (const auto fluid = fluidFieldHandOff.handOff(host, fluidItems, error); fluid != Result::Ok) return fluid;
    return handOffPointSets(host, emitters, error); // #140: GPU Point Sets CPU readers read, a few frames late
}

void PackageGpuRenderer::Impl::stop()
{
    if (stopping)
    {
        return;
    }
    stopping = true;
    fluids.reset();
    volumes.reset();
    if (rootId != 0) {
        if (auto* root = godot::Object::cast_to<godot::Node3D>(godot::ObjectDB::get_instance(rootId))) {
            // Playback can end during its owner's tree-exit notification.
            // Hide immediately without changing the tree in that callback.
            root->hide();
            root->queue_free();
        }
    }
    rootId = 0;
    for (auto& emitter : emitters)
    {
        this->release(emitter);
    }
    emitters.clear();
}

PackageGpuRenderer::Impl::~Impl()
{
    stop();
    if (!device) {
        return;
    }
    const auto release = [this](const godot::RID& resource) {
        if (resource.is_valid()) {
            device->free_rid(resource);
        }
    };
    auto error = String{};
    runOnRenderThread([&]() {
        for (const auto& texture : flowTextures)
        {
            release(texture);
        }
        for (const auto& buffer : standIns)
        {
            release(buffer);
        }
        topologyPipelines.release(*device);
        metaballPipelines.release(*device);
        constraintPipelines.release(*device);
        sortPipelines.release(*device);
        livePipelines.release(*device);
        fieldReducePipeline.release(*device);
        fieldGatherPipeline.release(*device);
        pointSetPipelines.release(*device);
        eventSpawnPipeline.release(*device); // #212
        blendPipeline.release(*device); // #250
        release(renderPipeline);
        release(renderShader);
        release(modelPipeline);
        release(modelShader);
        release(spritePipeline);
        release(spriteShader);
        release(channelPipeline);
        release(channelShader);
        release(publishPipeline);
        release(publishShader);
        release(selectedPublishPipeline);
        release(selectedPublishShader);
        release(fieldSampler);
        release(emptyField);
        release(pipeline);
        release(shader);
        release(tracePipeline);
        release(traceShader);
        release(receiptPipeline);
        release(receiptShader);
        return Result::Ok;
    }, error);
    // The RenderingServer owns the global device; never delete it.
}

} // namespace liberafx::godot_adapter
