using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// #416 (docs/design/game-seed.md §7): the cards through which a particle system set to Truly Random reaches a part of the effect
/// that is to repeat. They never move the shared source, but places, counts and moments go through them.
/// </summary>
public static class SystemSeedReaders
{
    private const string kSignalKind = "CpuParticleOutputSignal";

    /// <summary>The cards that read the particles of system <paramref name="id"/> by its name (Particle Points, Event Points,
    /// Particle Fields), and those by which it sends Signals; empty unless the system is Truly Random in an effect that is not.</summary>
    public static IReadOnlyList<string> Of(GraphSnapshot root, Guid id)
    {
        if (root.Seed?.Source == SeedSource.TrulyRandom) return [];
        foreach (var scope in Scopes(root))
        {
            if (WorldFieldTable.ScopeParticleSystems(scope).FirstOrDefault(node => node.Id == id) is not { } system) continue;
            if (SystemSeedSetting.Of(system) != SystemSeedSource.TrulyRandom) return [];
            var signals = system.ChildGraph is { } inside ? Cards(inside).Where(node => node.Kind.Value == kSignalKind) : [];
            return Cards(scope).Where(node => ReadName(node) == system.Name).Concat(signals)
                .Select(node => node.Name).Distinct(StringComparer.Ordinal).ToArray();
        }
        return [];
    }

    /// <summary>The Truly Random system that card <paramref name="id"/> reads, null when it reads none or the whole effect is.</summary>
    public static string? SourceOf(GraphSnapshot root, Guid id)
    {
        if (root.Seed?.Source == SeedSource.TrulyRandom) return null;
        foreach (var scope in Scopes(root))
        {
            if (Cards(scope).FirstOrDefault(node => node.Id == id) is not { } card) continue;
            return ReadName(card) is { } name && WorldFieldTable.ScopeParticleSystems(scope).FirstOrDefault(node => node.Name == name) is { } system &&
                SystemSeedSetting.Of(system) == SystemSeedSource.TrulyRandom ? name : null;
        }
        return null;
    }

    private static string? ReadName(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == "system")?.Value is { ValueKind: JsonValueKind.String } value &&
        value.GetString() is { Length: > 0 } name ? name : null;

    // The effect and each Spawnable Group in it: a card finds systems of its own scope only.
    private static IEnumerable<GraphSnapshot> Scopes(GraphSnapshot graph)
    {
        yield return graph;
        foreach (var node in Cards(graph))
            if (node is { ChildGraph: { } child } && node.Kind == GraphNodeKind.SpawnableGroup)
                foreach (var scope in Scopes(child)) yield return scope;
    }

    private static IEnumerable<GraphNodeSnapshot> Cards(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        node.ChildGraph is { } child && node.Kind != GraphNodeKind.SpawnableGroup ? Cards(child).Prepend(node) : [node]);
}
