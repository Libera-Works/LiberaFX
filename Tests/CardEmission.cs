using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

/// <summary>
/// How many particles a GPU card of a test gives. The Emission nodes in the card decide that (#564); the rate and the burst in its GpuProgram are
/// overwritten by them without a word. So a test that wants other numbers on a made card (a sample, a fixture) writes them here.
/// </summary>
internal static class CardEmission
{
    /// <summary>The card with this rate and this burst at the start, in its nodes and in its program.</summary>
    internal static GraphNodeSnapshot With(GraphNodeSnapshot card, double rate, uint burst)
    {
        var child = card.ChildGraph ?? new([], []);
        var old = ParticleEmission.Stage(child);
        if (old is not null && !ParticleEmission.TryStaticDefaults(child, out _, out _))
            throw new InvalidOperationException($"'{card.Name}' has an Emission graph of its own: change its nodes, not its rate and burst.");
        var stage = ParticleEmission.Create(card.Id, rate, burst);
        if (old is not null) stage = old with { ChildGraph = stage.ChildGraph };
        card = card with { ChildGraph = child with { Nodes = [stage, .. child.Nodes.Where(node => !ParticleEmission.IsStage(node.Kind))] } };
        var state = GpuParticleEditorService.ReadState(card);
        return WithState(card, state with { Program = state.Program with { SpawnRate = rate, InitialBurst = burst } });
    }

    /// <summary>The card with this state. Refuses a rate or a burst that its Emission nodes would overwrite.</summary>
    internal static GraphNodeSnapshot WithState(GraphNodeSnapshot card, GpuEditorState state)
    {
        var before = GpuParticleEditorService.ReadState(card).Program;
        var changed = (before.SpawnRate ?? 0, before.InitialBurst ?? 0) != (state.Program.SpawnRate ?? 0, state.Program.InitialBurst ?? 0);
        if (changed && ParticleEmission.Stage(card.ChildGraph) is not null && !(ParticleEmission.TryStaticDefaults(card.ChildGraph, out var rate, out var burst) &&
            rate == (state.Program.SpawnRate ?? 0) && burst == (state.Program.InitialBurst ?? 0)))
            throw new InvalidOperationException($"'{card.Name}' has Emission nodes, they overwrite the rate and the burst of its program: use {nameof(CardEmission)}.{nameof(With)}.");
        return GpuParticleEditorService.WithState(card, state);
    }
}
