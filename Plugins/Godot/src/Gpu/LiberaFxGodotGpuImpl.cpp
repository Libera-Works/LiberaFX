#include "LiberaFxGodotGpuImpl.h"
#include "LiberaFxGodotGpuWorldBatch.h"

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
    releaseGpuLights(emitter.lights);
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
        releaseTopologies(*device, emitter.topologies);
        releaseMetaball(*device, emitter.metaballSurface);
        releaseConstraints(*device, emitter.constraintSolver);
        releaseParticleSources(*device, emitter.fieldSources);
        releasePointSetPublishes(*device, emitter.pointSetSnapshots);
        // Godot frees a uniform set with any resource it references: free only live sets.
        emitter.stepWork.release(*device);
        for (auto& kernel : emitter.kernelResources) {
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
        emitter.graphWork.release(*device);
        freeViewVariants(*device, emitter);
        // Its uniform set references the MultiMesh buffer: free it before the MultiMesh goes.
        emitter.instanceWork.release(*device);
        releaseParameterPass(*device, emitter.parameterPass); // #300
        releaseLive(*device, emitter.live); // #295
        releaseDrawBoxes(*device, emitter.drawBoxes); // #413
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
        for (auto* resource : {&emitter.renderStorage,
            &emitter.renderOutputs, &emitter.renderOutput, &emitter.registers,
            &emitter.spriteTimeline, &emitter.spriteCustom, &emitter.spriteChannels})
        {
            if (resource->is_valid())
            {
                device->free_rid(*resource);
                *resource = RID{};
            }
        }
        if (std::exchange(emitter.borrowed, false)) emitter.particles = emitter.drawnParticles = RID{}; // #562
        if (emitter.pooled()) gpu_runtime_detail::releaseGpuPoolSlot(emitter); // #278: the chunk's, not ours
        if (emitter.particles.is_valid())
        {
            device->free_rid(emitter.particles);
            emitter.particles = RID{};
        }
        for (auto* blend : {&emitter.previousParticles, &emitter.drawnParticles}) // #250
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
        if (emitter.spawnState.is_valid())
        {
            device->free_rid(emitter.spawnState);
            emitter.spawnState = RID{};
            emitter.eventSpawnDrops.reset();
            emitter.eventsTaken = false;
        }
        if (emitter.worldFields.is_valid())
        {
            device->free_rid(emitter.worldFields);
            emitter.worldFields = RID{};
        }
        emitter.worldFieldCapacity = 0;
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
    emitter.flowMaps = {}; // borrowed
    emitter.fieldMappingData = PackedByteArray{};
    emitter.outputTexture.unref();
    emitter.material.unref();
    emitter.multiMesh.unref();
    emitter.spriteChannelTexture.unref();
    emitter.renderOutputTexture.unref();
    emitter.topologies.clear();
}

auto PackageGpuRenderer::Impl::publishSources(SpawnableHost& host, String& error) -> Result
{
    for (auto& emitter : emitters)
    {
        // #92: a GPU system's points are in its simulation space; its Draw Matrix places them in effect world.
        auto draw = std::array<double, 16>{};
        std::copy_n(emitter.renderRows.begin() + 16, draw.size(), draw.begin());
        for (auto& item : emitter.fieldSources)
        {
            if (const auto added = item.add(host, emitter.containerId, emitter.instanceId, emitter.nodeId, error); added != Result::Ok) return added;
            if (!item.source->place(draw.data())) return fail(error, "Cannot place GPU particles in the World Field", Result::NotReady);
        }
        for (const auto& snapshot : emitter.particleResources().pointSetSnapshots)
            if (const auto added = snapshot->add(host, emitter.containerId, emitter.instanceId, emitter.nodeId, error); added != Result::Ok) return added;
    }
    const auto published = host.publishGpuSources();
    return published == Result::Ok ? published : fail(error, "Cannot hand GPU particles or a fluid to the effect", published);
}

void PackageGpuRenderer::Impl::stop()
{
    if (stopping)
    {
        return;
    }
    stopping = true;
    gpu_runtime_detail::settleGpuWorldBatch(waits); // it draws and steps these emitters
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
        release(emptyWorldFields);
        release(fieldSampler);
        release(emptyField);
        return Result::Ok;
    }, error);
    // The RenderingServer owns the global device; never delete it. The compute programs stay for the next player (#304).
}

} // namespace liberafx::godot_adapter
