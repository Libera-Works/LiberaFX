// #150 GPU Light Renderer (docs/site/light-renderer.md). A fake light never leaves the GPU: the views that see the card's box make
// lights of the Render Graph's rows (LiberaFakeLights.h). Engine lights are the renderer's: the rows are read back as a GPU decal's
// (LiberaGpuDecalRows.cpp), Core chooses among them, and the lights follow the particles a few frames late. Those of fake lights are read
// back only while a lit Fluid 3D in the world takes its lights from them.
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::SpawnGpuLights(FInstance& instance, int32 index, const FDefinition::FGpuModel& model)
{
    auto lights = MakeUnique<FLiberaLightCard>();
    if (liberafx::draw::LightCard::create(model.Light, lights->Card) != liberafx::Result::Ok)
        return Fail(TEXT("Could not create a GPU light renderer."));
    instance.GpuLights.Add(index, MoveTemp(lights));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateGpuLights(FInstance& instance, int32 index, FLiberaGpuEffectRuntime& runtime, bool visible,
    const FMatrix& inverseView, const FVector& origin, const FVector4d& projection)
{
    const auto& model = instance.Definition->GpuModels[index];
    const auto* found = instance.GpuLights.Find(index);
    auto input = liberafx::draw::LightCardInput{};
    if (!found || !*found || !FLiberaLightCard::Input(Owner, input)) return true;
    auto& lights = **found;
    input.visible = visible;
    auto& values = ReadbackRows;
    auto stride = 0;
    int32 slots[6];
    uint64 ticket = 0;
    double toHost[16];
    auto rows = liberafx::draw::LightRows{};
    if (runtime.ConsumeDecalRows(model.FlowId, values, stride, slots, &ticket) && stride > 0 &&
        LiberaCpuGpuFrames::EffectToHostLanes(Owner.EffectCoordinateBasis(), toHost))
    {
        rows.values = values.GetData();
        rows.stride = static_cast<std::size_t>(stride);
        rows.count = static_cast<std::size_t>(values.Num() / stride);
        for (auto slot = 0; slot < 4; ++slot) rows.slots[slot] = static_cast<std::size_t>(slots[slot]);
        const auto place = Owner.EffectOriginHost(); // #144 stage 5: the rows are relative to it
        for (auto lane = 0; lane < 12; ++lane) rows.toWorld[lane] = toHost[lane] + (lane % 4 == 3 ? place[lane / 4] : 0.0);
        rows.unitsPerMetre = input.unitsPerMetre;
        rows.time = runtime.GetSimulationTime();
        input.rows = &rows;
        input.ticket = ticket;
    }
    if (lights.Card->update(input) != liberafx::Result::Ok) return Fail(TEXT("Could not read the GPU lights."));
    if (auto* fake = lights.Show(Owner))
    {
        const auto placement = InstancePlacement(model.Placement, instance);
        const auto fixed = placement.BoundsMode == ELiberaBoundsMode::Fixed || placement.BoundsMode == ELiberaBoundsMode::Camera;
        fake->ShowRows(runtime.LightSource(model.FlowId), {inverseView, origin, projection},
            fixed ? placement.TrueBox(&Owner.Effect(), FBox(ForceInit)) : FBox(ForceInit), placement.ViewToken, placement.LodToken);
    }
    if (const auto wanted = lights.Card->ticket()) runtime.RequestDecalRows(model.FlowId, inverseView, origin, projection, wanted);
    return true;
}
