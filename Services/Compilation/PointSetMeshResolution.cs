using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Compilation;

// #97 (docs/design/engine-resources.md): an Engine Mesh / Skeletal Mesh Point Set's `mesh` is a resource slot
// (location "mesh", kind model). When a package is made for one engine project, the slot's value becomes that
// project's asset reference, as render slots do.
public static class PointSetMeshResolution
{
    public const string Location = "mesh";

    public static bool IsMeshNode(GraphNodeKind kind) =>
        kind.Value is PointSetTable.EngineMeshKind or PointSetTable.SkeletalMeshKind;

    public static GraphSnapshot Apply(GraphSnapshot graph, IRenderResourceBindingContext context)
    {
        return Visit(graph, Array.Empty<Guid>());

        GraphSnapshot Visit(GraphSnapshot current, IReadOnlyList<Guid> path)
        {
            var changed = false;
            var nodes = current.Nodes.Select(node =>
            {
                var updated = node;
                if (IsMeshNode(node.Kind))
                {
                    var legacy = PointSetTable.EffectiveValue(node, Location).GetString() ?? "";
                    var resolved = context.ResolvePath(node.Id, Location, "model", legacy, path);
                    if (resolved != legacy)
                        updated = node with
                        {
                            Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != Location),
                                new NodeParameterSnapshot(Location, "string", JsonSerializer.SerializeToElement(resolved))]
                        };
                }
                if (updated.ChildGraph is { } child)
                {
                    var visited = Visit(child, ResourceIdentityScope.Child(path, updated.Id));
                    if (!ReferenceEquals(visited, child)) updated = updated with { ChildGraph = visited };
                }
                changed |= !ReferenceEquals(updated, node);
                return updated;
            }).ToArray();
            return changed ? current with { Nodes = nodes } : current;
        }
    }
}
