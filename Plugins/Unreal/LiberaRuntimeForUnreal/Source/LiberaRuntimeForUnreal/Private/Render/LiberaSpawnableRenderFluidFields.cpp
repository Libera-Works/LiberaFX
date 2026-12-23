// Fluid Field (docs/design/field-kinds.md §7.1): hands each tagged fluid's read-back coarse grid to the
// native host, where Collect Libera Fluids Fields find it by tags.
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::PublishFluidField(const FInstance& instance, ULiberaGpuEffectRuntime& gpu, uint32 source,
    const double* fieldDraw)
{
    const auto* field = gpu.GetFluidField();
    double boxMin[3], boxSize[3];
    if (!field || !gpu.GetFluidFieldBox(boxMin, boxSize)) return true;
    FluidFieldSourcesSeen.Add(source);
    // Registered with an empty (still) grid first, so the next advance can tell whether a Field collects
    // the tags; the fluid reduces and reads back only while one does.
    const auto registered = FluidFieldSources.Contains(source);
    const auto collected = registered && Owner.IsFluidFieldSourceCollected(source);
    gpu.SetFluidFieldEnabled(collected);
    auto cells = TArray<float>{};
    auto domainToEffect = std::array<double, 16>{};
    auto latency = int32{};
    const auto fresh = gpu.ConsumeFluidField(cells, domainToEffect, latency);
    const auto flowing = fresh && collected && cells.Num() == field->CellCount() * 4;
    // Grids arrive a few frames late; once nobody collects, the source goes still again.
    if (registered && !flowing && (collected || !FluidFieldSourcesWithFlow.Contains(source))) return true;
    if (!flowing)
    {
        cells.Init(0.0f, field->CellCount() * 4);
        for (auto index = 0; index < 16; ++index) domainToEffect[index] = fieldDraw[index];
    }
    const uint32 dims[3] = {uint32(field->Dims.X), uint32(field->Dims.Y), uint32(field->Dims.Z)};
    if (Owner.SetFluidFieldSource(source, field->Tags, domainToEffect.data(), boxMin, boxSize, dims, cells.GetData()) !=
        ELiberaRuntimeResult::Ok)
        return Fail(TEXT("Cannot hand a fluid to the World Field."));
    if (!registered && Owner.SetFieldSourceScope(liberafx::FieldSourceKind::Fluid, source, instance.Container,
            instance.Container.IsValid() ? instance.Id : 0) != ELiberaRuntimeResult::Ok)
        return Fail(TEXT("Cannot tell which effect a fluid of the World Field belongs to."));
    FluidFieldSources.Add(source);
    if (flowing) FluidFieldSourcesWithFlow.Add(source);
    else FluidFieldSourcesWithFlow.Remove(source);
    return true;
}
