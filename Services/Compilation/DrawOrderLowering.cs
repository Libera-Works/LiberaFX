using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

/// <summary>
/// The compiler's draw order pass (docs/design/sort-order.md §3, #130). It runs on the authored document, before any
/// lowering copies or moves renderers, and rewrites every renderer card's hidden parameters into what the package
/// writes: "sortGroup" becomes the index of its scope's Sort Group (a number; "" or an unknown name is the first group)
/// and "sortOrder" the dense rank 0..n−1 inside its section (scope × Target × group; ties keep the graph order).
/// RenderTargets.Resolve reads them into each renderer's "target". The scopes' Sort Groups are returned for the render
/// configurations ("sortGroups").
/// </summary>
public static class DrawOrderLowering
{
    public const string GroupsProperty = "sortGroups";

    /// <summary>The Sort Groups of each scope: the root under null, each Spawnable Group under its node id.</summary>
    public sealed class Table
    {
        internal Dictionary<Guid, IReadOnlyList<SortGroup>> Spawnables { get; } = [];
        public IReadOnlyList<SortGroup> Root { get; internal set; } = DrawOrder.DefaultGroups;
        public static Table Default { get; } = new();

        public IReadOnlyList<SortGroup> For(Guid? scope) =>
            scope is { } id ? Spawnables.GetValueOrDefault(id) ?? DrawOrder.DefaultGroups : Root;
    }

    public static GraphSnapshot Lower(GraphSnapshot graph, out Table table)
    {
        table = new Table();
        IReadOnlyList<DrawOrderScope> scopes;
        try { scopes = DrawOrder.Build(graph); }
        catch (InvalidDataException error) { throw new InvalidDataException("Draw order: " + error.Message, error); }
        var changes = new Dictionary<Guid, IReadOnlyList<NodeParameterSnapshot>>();
        foreach (var scope in scopes)
        {
            if (scope.GroupId is { } id) table.Spawnables[id] = scope.Groups;
            else table.Root = scope.Groups;
            var ranks = DrawOrder.Ranks(scope);
            foreach (var entry in scope.Entries)
            {
                var (group, order) = ranks[entry.Renderer.Id];
                var parameters = DrawOrderEdits.With(entry.Renderer.Parameters, DrawOrder.GroupParameterId, "int",
                    JsonSerializer.SerializeToElement(group ?? 0));
                changes[entry.Renderer.Id] = DrawOrderEdits.With(parameters, DrawOrder.OrderParameterId, "int",
                    JsonSerializer.SerializeToElement(order));
            }
        }
        return DrawOrderEdits.Apply(graph, changes);
    }
}
