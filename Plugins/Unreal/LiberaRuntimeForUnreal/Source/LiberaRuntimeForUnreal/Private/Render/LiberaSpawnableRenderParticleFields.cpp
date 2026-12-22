// Particle Field (#120, docs/design/field-kinds.md §10.6): hands each GPU particle system's read-back Particle Field
// grids to the native host, where the Field rows they feed sum them.
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/engine/Fields/LbParticleField.h"

bool FLiberaSpawnableRenderState::FImpl::PublishParticleFields(ULiberaGpuEffectRuntime& gpu, const uint32 (&key)[6],
    const double* fieldDraw)
{
    for (auto index = 0; index < gpu.GetParticleFieldCount(); ++index)
    {
        const auto* gather = gpu.GetParticleField(index);
        if (!gather) continue;
        uint32 sourceKey[7] = {key[0], key[1], key[2], key[3], key[4], key[5], uint32(gather->Field)};
        const auto source = FCrc::MemCrc32(sourceKey, sizeof(sourceKey));
        ParticleFieldSourcesSeen.Add(source);
        // The Field's box is axis-aligned in effect world; the GPU pass maps simulation positions there through
        // the system's Draw Matrix.
        const double boxMin[3] = {gather->BoxMin.X, gather->BoxMin.Y, gather->BoxMin.Z};
        float rows[12];
        if (!liberafx::particle_field::gridFromSimulation(fieldDraw, boxMin, gather->Cell, rows))
            return Fail(TEXT("GPU Draw Matrix cannot map a Particle Field (not finite)."));
        // Registered with an empty grid first, so the next advance can tell whether the Field takes the source;
        // the system gathers and reads back only while it does.
        const auto registered = ParticleFieldSources.Contains(source);
        const auto collected = registered && Owner.IsParticleFieldSourceCollected(source);
        gpu.SetParticleFieldGather(index, collected, rows);
        auto cells = TArray<uint32>{};
        auto latency = int32{};
        const auto fresh = gpu.ConsumeParticleField(index, cells, latency);
        const auto filled = fresh && collected && cells.Num() == gather->CellCount() * int32(liberafx::particle_field::kLbWordsPerCell);
        // Grids arrive a few frames late; once nobody takes the source, it goes empty again.
        if (registered && !filled && (collected || !ParticleFieldSourcesWithCells.Contains(source))) continue;
        if (!filled) cells.Init(0u, gather->CellCount() * int32(liberafx::particle_field::kLbWordsPerCell));
        const uint32 dims[3] = {uint32(gather->Dims.X), uint32(gather->Dims.Y), uint32(gather->Dims.Z)};
        if (Owner.SetParticleFieldSource(source, uint32(gather->Field), dims, cells.GetData()) != ELiberaRuntimeResult::Ok)
            return Fail(TEXT("Cannot hand GPU particles to a Particle Field."));
        ParticleFieldSources.Add(source);
        if (filled) ParticleFieldSourcesWithCells.Add(source);
        else ParticleFieldSourcesWithCells.Remove(source);
    }
    return true;
}

void FLiberaSpawnableRenderState::FImpl::RetireParticleFieldSources()
{
    for (const auto source : ParticleFieldSources)
        if (!ParticleFieldSourcesSeen.Contains(source))
            Owner.SetParticleFieldSource(source, 0, nullptr, nullptr); // the system's instance is gone
    ParticleFieldSources = ParticleFieldSources.Intersect(ParticleFieldSourcesSeen);
    ParticleFieldSourcesWithCells = ParticleFieldSourcesWithCells.Intersect(ParticleFieldSourcesSeen);
    ParticleFieldSourcesSeen.Reset();
}
