// What the CPU reads of a GPU system (docs/design/foundation-2.md section 2.2): Core decides when, records it, decodes what came back and hands it
// to the host (LbGpuSource.h). Here the sources of a runtime get to the host, their place and the buffers of their lists.
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuCopies.h"
#include "LiberaGpuState.h"
#include "LiberaGpuWork.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

using liberafx::gpu::GpuSourceKind;

void FLiberaGpuState::AddSourcePasses(FRDGBuilder& graph, FRDGBufferRef particles)
{
    static auto builder = liberafx::gpu_work::Builder{}; // render thread; keeps its memory
    for (const auto& source : Sources)
    {
        builder.reset();
        if (source->kind() == GpuSourceKind::Points) source->addPoints(builder, 0, uint32(Capacity), ParticleLayout);
        else source->addGrid(builder, 0, uint32(Capacity), ParticleLayout);
        if (builder.view().dispatchCount == 0) continue; // nobody reads it now, or all copies are on their way
        RDG_EVENT_SCOPE(graph, "LiberaGpu.FieldSource");
        AddLiberaGpuWork(graph, builder.view(), {{particles, nullptr}}, nullptr, *ProfileName);
    }
}

liberafx::Result FLiberaGpuEffectRuntime::PlaceSources(liberafx::SpawnableHost& host, const liberafx::SpawnableScope& scope, const uint8* node)
{
    check(IsInGameThread());
    if (!State) return liberafx::Result::Ok;
    LiberaGpuCopies::Collect();
    if (HostSources.IsEmpty())
    {
        const auto add = [&](const std::shared_ptr<liberafx::gpu::GpuSource>& source)
        {
            // Of its own: the render thread may hold the source for some frames after this runtime has let go of it.
            auto known = std::shared_ptr<liberafx::gpu::GpuSource>(std::make_shared<std::shared_ptr<liberafx::gpu::GpuSource>>(source), source.get());
            const auto result = host.addGpuSource(known, scope, node);
            if (result == liberafx::Result::Ok) HostSources.Add(MoveTemp(known));
            return result;
        };
        for (const auto& source : State->Sources)
            if (const auto result = add(source); result != liberafx::Result::Ok) return result;
        if (State->FluidField)
            if (const auto result = add(State->FluidField->Source); result != liberafx::Result::Ok) return result;
        if (!State->Volume) // only the GPU reads the spray of a water
            for (const auto& publish : State->PointSetPublishes)
                if (const auto result = add(publish->Source); result != liberafx::Result::Ok) return result;
    }
    if (!FluidConfiguration && !Fluid3DConfiguration) return liberafx::Result::Ok;
    auto domain = FMatrix44f::Identity;
    if (const auto* flat = FluidConfiguration.Get())
        domain = FLiberaGpuFluid2DConfiguration::DomainToEffect(
            FLiberaGpuFluid2DConfiguration::DomainToHost(flat->LocalToWorld, flat->Settings.model), flat->EffectToHost, flat->SizeScale);
    else domain = Fluid3DConfiguration->DomainToEffect();
    double fluid[16], effect[16]; // the cells of a Fluid 3D are points in effect space
    for (auto lane = 0; lane < 16; ++lane)
    {
        fluid[lane] = domain.M[lane / 4][lane % 4];
        effect[lane] = lane % 5 == 0 ? 1 : 0;
    }
    for (const auto& source : HostSources)
        if (!source->place(source->kind() == GpuSourceKind::FluidGrid ? fluid : effect)) return liberafx::Result::InvalidArgument;
    return liberafx::Result::Ok;
}

bool FLiberaGpuEffectRuntime::SetFluidReads(std::shared_ptr<const liberafx::gpu_payload::FluidField> field,
    std::shared_ptr<const liberafx::gpu_payload::FieldSource> cells, std::shared_ptr<const std::vector<liberafx::gpu_payload::SurfaceEvents>> events, uint32 seed)
{
    check(IsInGameThread());
    if (State || (!FluidConfiguration && !Fluid3DConfiguration))
    {
        LastError = TEXT("What others read of a fluid needs the configured fluid, before Play.");
        return false;
    }
    if (FluidConfiguration)
    {
        FluidConfiguration->FluidField = MoveTemp(field);
        FluidConfiguration->Settings.instanceSeed = seed;
    }
    else
    {
        Fluid3DConfiguration->FluidField = MoveTemp(field);
        Fluid3DConfiguration->Cells = MoveTemp(cells);
        Fluid3DConfiguration->SurfaceEvents = MoveTemp(events);
        Fluid3DConfiguration->Seed = Fluid3DConfiguration->Settings.instanceSeed = seed;
    }
    return true;
}
