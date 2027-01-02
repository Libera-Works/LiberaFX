// Copyright (c) LIBERA FX contributors.
// #302 (docs/design/project-renderers.md): draws of a project's own renderer. LiberaProjectDraws.h calls the project's code; a renderer
// that nobody registered is left out, counted and named.
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

bool FLiberaSpawnableRenderState::FImpl::ReadCpuProject(const liberafx::draw::Draw& description, FCpuParticleDraw& draw)
{
    draw.Id = Guid(description.nodeId);
    draw.SystemId = Guid(description.systemNodeId);
    draw.Project = MakeShared<liberafx::draw::Draw>(description);
    if (description.materials.empty()) return true;
    if (!ReadEngineMaterial(description.materials, description.textures, description.inputs, false, draw.SpriteMaterial)) return false;
    draw.Material.Reset(draw.SpriteMaterial.Materials[0].Get());
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::SpawnCpuProject(const FCpuParticleDraw& system, LiberaCpuParticleRendering::FBatch& batch)
{
    auto* material = static_cast<UMaterialInterface*>(nullptr);
    if (system.Material.IsValid())
    {
        auto values = LiberaSharedMaterials::FValues{system.Material.Get()};
        AddMaterialValues(system.SpriteMaterial, 0, values);
        material = ShareMaterial(values);
        if (!material) return Fail(TEXT("Could not create the material of a project's renderer."));
    }
    batch.Project = MakeUnique<FLiberaProjectDrawOwner>(MakeShared<FLiberaProjectDraw>(Owner.Effect(), system.Project.ToSharedRef(), material,
        system.Placement.SortPriority()));
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::UpdateCpuProject(FInstance& instance, const FCpuParticleDraw& system,
    LiberaCpuParticleRendering::FBatch& batch)
{
    auto* host = Owner.RenderHost();
    if (!host || !batch.Project) return Fail(TEXT("A draw of a project's renderer lost its effect."));
    auto& project = *batch.Project->Draw;
    if (!Owner.GetOwner() || !Shown())
    {
        project.Hide();
        return true;
    }
    auto result = liberafx::Result::Ok;
    auto* frame = project.Frame(result);
    if (result != liberafx::Result::Ok) return Fail(TEXT("Could not create the frame of a project's renderer."), ToLiberaResult(result));
    if (!frame) return true;
    auto camera = FHostView{};
    auto view = camera.Read(*this, instance, system);
    auto owner = liberafx::host::HostTransform{};
    if (LiberaDrawPlacement::OwnerToWorld(&Owner.Effect(), owner)) view.ownerToWorld = owner.data();
    result = frame->update(*host, ScopeOf(instance), view);
    if (result != liberafx::Result::Ok) return Fail(TEXT("Could not read the particles of a project's renderer."), ToLiberaResult(result));
    project.Wait();
    return true;
}

// The draws that nobody draws now, and into each one of every renderer's name.
int32 FLiberaSpawnableRenderState::FImpl::MissingDraws(const FDefinition& definition, TArray<const liberafx::draw::ProjectRenderer*>* each)
{
    auto count = 0;
    for (const auto& draw : definition.CpuParticles)
    {
        if (!draw.Project || FLiberaProjectDraw::Find(*draw.Project->project)) continue;
        ++count;
        const auto* renderer = &*draw.Project->project;
        if (each && !each->ContainsByPredicate([&](const auto* known) { return known->name == renderer->name; })) each->Add(renderer);
    }
    return count;
}

void FLiberaSpawnableRenderState::GetMissingRenderers(TArray<FString>& names) const
{
    auto each = TArray<const liberafx::draw::ProjectRenderer*>{};
    for (const auto& definition : Impl->Definitions) FImpl::MissingDraws(*definition.Value, &each);
    names.Reset();
    for (const auto* renderer : each) names.Add(Text(renderer->name));
}

void FLiberaSpawnableRenderState::CountMissingRenderers(const FGuid& container, liberafx::SpawnableHost& host) const
{
    if (const auto* definition = Impl->Definitions.Find(container))
        if (const auto count = FImpl::MissingDraws(**definition); count != 0)
            static_cast<void>(host.addEngineCount(liberafx::StatisticsCounter::RendererMissing, uint64(count)));
    if (container.IsValid()) return;
    auto each = TArray<const liberafx::draw::ProjectRenderer*>{};
    for (const auto& definition : Impl->Definitions) FImpl::MissingDraws(*definition.Value, &each);
    static TSet<FString> Warned; // game thread, one run: each reason once
    for (const auto* renderer : each)
    {
        auto known = false;
        const auto reason = FLiberaProjectDraw::Missing(*renderer);
        Warned.Add(reason, &known);
        if (!known)
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: Effect '%s': %s"), *Impl->Owner.Effect().GetPathName(), *reason);
    }
}
