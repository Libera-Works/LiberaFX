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

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuLight(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    auto* host = Owner.RenderHost();
    if (!host || !batch.Light.Card) return Fail(TEXT("A CPU light batch lost its effect."));
    auto input = liberafx::draw::LightCardInput{};
    if (!FLiberaLightCard::Input(Owner, input)) return true;
    const auto* actor = Owner.GetOwner();
    const auto* root = actor ? actor->GetRootComponent() : nullptr;
    if (!actor || (root && !root->IsVisible()) || actor->IsHidden() || BudgetHidden())
    {
        batch.Light.Hide();
        return true;
    }
    auto scope = liberafx::SpawnableScope{};
    if (instance.Container.IsValid())
    {
        scope.kind = liberafx::SpawnableScopeKind::Instance;
        LiberaNodeIdBytes(instance.Container, scope.containerId);
        scope.instanceId = static_cast<uint64>(instance.Id);
    }
    // One list for every view (docs/design/light-renderer.md section 4): a Render Graph that reads the camera follows one, as a decal's.
    auto view = std::array<double, 16>{};
    auto projection = std::array<double, 4>{};
    auto& seen = input.view;
    if (system.ViewDependent != 0)
    {
        if (NeedsViews(system.ViewDependent))
            LiberaDrawViews::WarnDecal(Owner, system.Placement.ViewToken, instance.Lod, system.Placement.LodEntry);
        auto location = FVector::ZeroVector;
        auto rotation = FQuat::Identity;
        auto lens = LiberaDefaultHostProjection();
        if (ReadRenderCamera(location, rotation, lens, instance.Definition->RenderView))
        {
            const auto axes = FRotationMatrix(rotation.Rotator());
            const FVector columns[]{axes.GetUnitAxis(EAxis::Y), axes.GetUnitAxis(EAxis::Z), axes.GetUnitAxis(EAxis::X), location};
            for (auto column = 0; column < 4; ++column)
                for (auto row = 0; row < 3; ++row) view[row * 4 + column] = columns[column][row];
            view[15] = 1;
            for (auto lane = 0; lane < 4; ++lane) projection[lane] = lens[lane];
            seen.cameraToWorld = view.data();
            seen.projection = projection.data();
        }
    }
    if (batch.Light.Card->update(*host, scope, input) != liberafx::Result::Ok) return Fail(TEXT("Could not read the CPU lights."));
    auto* fake = batch.Light.Show(Owner);
    if (!fake) return true;
    const auto placement = InstancePlacement(system.Placement, instance);
    fake->Show(batch.Light.Card->lights(), placement.ViewToken, placement.LodToken);
    return true;
}
