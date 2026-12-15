using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Dependencies;

namespace LiberaFx.Services.Compilation;

/// <summary>#203 (dependency-graph.md §7): what a package's effect references, reads and publishes.</summary>
public enum PackageDependencyKind : byte { EmbeddedEffect = 1, Resource = 2, Read = 3, Publish = 4, Library = 5 }

/// <param name="Id">The asset or resource id; Empty for a channel or a path fallback.</param>
/// <param name="Name">A channel's tag; a reference's display name (a path fallback's path).</param>
public sealed record PackageDependency(PackageDependencyKind Kind, DependencyStrength Strength,
    DependencyChannelCategory Category, Guid Id, string Name)
{
    public const int MaximumCount = 4096;
    public const int MaximumNameBytes = 512;

    /// <summary>The table for a package compiled from <paramref name="root"/>: the Effect nodes' content is compiled
    /// in, so their reads, publishes and resources are listed too, and every effect played at any depth.</summary>
    /// <param name="engineIdentity">#217: for a package exported for one engine, the engine asset a resource id is
    /// bound to (an Unreal object path, a Unity GUID:local id, a Godot res:// path); the entry's name is then that
    /// identity, so the engine checks its hard resources from the table alone. Null or no binding: the display name.</param>
    public static IReadOnlyList<PackageDependency> From(GraphSnapshot root, Func<Guid, string?>? engineIdentity = null)
    {
        var list = EffectDependencies.Collect(root, null, "", embedded: true);
        var targets = list.Targets.GroupBy(item => item.Key).ToDictionary(item => item.Key, item => item.First());
        var result = new List<PackageDependency>();
        var seen = new HashSet<(PackageDependencyKind, DependencyChannelCategory, Guid, string)>();
        foreach (var edge in list.Edges)
        {
            var target = targets[edge.To];
            PackageDependency? item = (edge.Kind, target.Kind) switch
            {
                (DependencyEdgeKind.Reference, DependencyVertexKind.Effect) =>
                    new(PackageDependencyKind.EmbeddedEffect, DependencyStrength.Hard, DependencyChannelCategory.None, target.Id, target.Name),
                (DependencyEdgeKind.Reference, DependencyVertexKind.Resource) =>
                    new(PackageDependencyKind.Resource, DependencyStrength.Hard, DependencyChannelCategory.None, target.Id,
                        target.Path ?? (target.Id != Guid.Empty ? engineIdentity?.Invoke(target.Id) : null) ?? target.Name),
                // #201: a shared-name read keeps the registry id (engines resolve publishers and library assets by it).
                // #215/#227: a library asset; a hard one is inside the package (its library block).
                (DependencyEdgeKind.Reference, DependencyVertexKind.Library) =>
                    new(PackageDependencyKind.Library, edge.Strength, target.Tag == DependencyKeys.SpriteLibrary
                        ? DependencyChannelCategory.None : DependencyChannelCategory.Points, target.Id, target.Name),
                (DependencyEdgeKind.Read, _) => new(PackageDependencyKind.Read, DependencyStrength.Soft, target.Category,
                    target.Category == DependencyChannelCategory.Points ? target.Id : Guid.Empty, target.Tag),
                (DependencyEdgeKind.Publish, _) => new(PackageDependencyKind.Publish, DependencyStrength.Soft, target.Category, Guid.Empty, target.Tag),
                _ => null // Groups: their content is already inside the effect
            };
            if (item is null) continue;
            item = item with { Name = Clip(item.Name) };
            if (seen.Add((item.Kind, item.Category, item.Id, item.Name))) result.Add(item);
        }
        if (result.Count > MaximumCount)
            throw new InvalidDataException($"An effect has at most {MaximumCount} dependencies (references, reads and publishes); this one has {result.Count}.");
        return result.OrderBy(item => item.Kind).ThenBy(item => item.Category).ThenBy(item => item.Name, StringComparer.Ordinal)
            .ThenBy(item => item.Id).ToArray();
    }

    private static string Clip(string name)
    {
        if (System.Text.Encoding.UTF8.GetByteCount(name) <= MaximumNameBytes) return name;
        var end = name.Length;
        while (end > 0 && System.Text.Encoding.UTF8.GetByteCount(name.AsSpan(0, end)) > MaximumNameBytes) end--;
        if (end > 0 && char.IsHighSurrogate(name[end - 1])) end--;
        return name[..end];
    }
}
