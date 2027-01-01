// Copyright (c) LIBERA FX contributors.
// #302 (docs/design/project-renderers.md): draws of a project's own renderer. Nothing registers one yet, so they are left out,
// counted and named.
#include "LiberaSpawnableRenderStateImpl.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

void FLiberaSpawnableRenderState::GetMissingRenderers(TArray<FString>& names) const
{
    names = Impl->MissingRenderers;
}

void FLiberaSpawnableRenderState::CountMissingRenderers(const FGuid& container, liberafx::SpawnableHost& host) const
{
    if (Impl->MissingRenderers.IsEmpty()) return;
    if (const auto* definition = Impl->Definitions.Find(container); definition && (*definition)->MissingRenderers != 0)
        static_cast<void>(host.addEngineCount(liberafx::StatisticsCounter::RendererMissing, uint64((*definition)->MissingRenderers)));
    if (container.IsValid()) return;
    static TSet<FString> Warned; // game thread, one run
    for (const auto& name : Impl->MissingRenderers)
    {
        auto known = false;
        Warned.Add(name, &known);
        if (!known)
            UE_LOG(LogTemp, Warning, TEXT("LIBERA FX: Effect '%s': no renderer '%s' is registered, so its draw is left out."),
                *Impl->Owner.Effect().GetPathName(), *name);
    }
}
