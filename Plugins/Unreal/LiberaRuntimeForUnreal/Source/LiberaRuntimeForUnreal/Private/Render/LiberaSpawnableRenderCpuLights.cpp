// #150 CPU Light Renderer (docs/site/light-renderer.md): Core decides which particles are lights, how strong and of which kind
// (draw::LightCard); LiberaLightCard.h shows them.
#include "LiberaSpawnableRenderStateImpl.h"
#include "Transport/LiberaNativeState.h"

bool FLiberaSpawnableRenderState::FImpl::ReadCpuLight(const liberafx::draw::Draw& description, FCpuParticleDraw& draw)
{
    draw.Id = Guid(description.nodeId);
    draw.SystemId = Guid(description.systemNodeId);
    draw.Light = MakeShared<liberafx::draw::Draw>(description);
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuLight(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch)
{
    return liberafx::draw::LightCard::create(*system.Light, batch.Light.Card) == liberafx::Result::Ok ||
        Fail(TEXT("Could not create a CPU light renderer."));
}

liberafx::SpawnableScope FLiberaSpawnableRenderState::FImpl::ScopeOf(const FInstance& instance)
{
    auto scope = liberafx::SpawnableScope{};
    if (!instance.Container.IsValid()) return scope;
    scope.kind = liberafx::SpawnableScopeKind::Instance;
    LiberaNodeIdBytes(instance.Container, scope.containerId);
    scope.instanceId = static_cast<uint64>(instance.Id);
    return scope;
}

liberafx::draw::RendererFrameView FLiberaSpawnableRenderState::FImpl::FHostView::Read(const FImpl& state, const FInstance& instance,
    const FCpuParticleDraw& system)
{
    auto seen = liberafx::draw::RendererFrameView{};
    if (system.ViewDependent == 0) return seen;
    if (NeedsViews(system.ViewDependent))
        LiberaDrawViews::WarnDecal(state.Owner, system.Placement.ViewToken, instance.Lod, system.Placement.LodEntry);
    auto location = FVector::ZeroVector;
    auto rotation = FQuat::Identity;
    auto lens = LiberaDefaultHostProjection();
    if (!state.ReadRenderCamera(location, rotation, lens, instance.Definition->RenderView)) return seen;
    const auto axes = FRotationMatrix(rotation.Rotator());
    const FVector columns[]{axes.GetUnitAxis(EAxis::Y), axes.GetUnitAxis(EAxis::Z), axes.GetUnitAxis(EAxis::X), location};
    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 3; ++row) Matrix[row * 4 + column] = columns[column][row];
    Matrix[15] = 1;
    for (auto lane = 0; lane < 4; ++lane) Projection[lane] = lens[lane];
    seen.cameraToWorld = Matrix.data();
    seen.projection = Projection.data();
    return seen;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuLight(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    auto* host = Owner.RenderHost();
    if (!host || !batch.Light.Card) return Fail(TEXT("A CPU light batch lost its effect."));
    auto input = liberafx::draw::LightCardInput{};
    if (!FLiberaLightCard::Input(Owner, input)) return true;
    if (!Owner.GetOwner() || !Shown())
    {
        batch.Light.Hide();
        return true;
    }
    // One list for every view (docs/design/light-renderer.md section 4).
    auto camera = FHostView{};
    input.view = camera.Read(*this, instance, system);
    if (batch.Light.Card->update(*host, ScopeOf(instance), input) != liberafx::Result::Ok) return Fail(TEXT("Could not read the CPU lights."));
    auto* fake = batch.Light.Show(Owner);
    if (!fake) return true;
    const auto placement = InstancePlacement(system.Placement, instance);
    fake->Show(batch.Light.Card->lights(), placement.ViewToken, placement.LodToken);
    return true;
}
