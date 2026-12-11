using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Services.Compilation;

// #97 (docs/design/engine-resources.md): an Engine Mesh / Skeletal Mesh Point Set's `mesh` is a resource slot
// (location "mesh", kind model). When a package is made for one engine project, the slot's value becomes that
// project's asset reference, as render slots do. #102: a Point Texture's `texture` is the same kind of slot
// (location "texture", kind texture).
public static class PointSetMeshResolution
{
    public const string Location = "mesh";

    public static bool IsMeshNode(GraphNodeKind kind) =>
        kind.Value is PointSetTable.EngineMeshKind or PointSetTable.SkeletalMeshKind;

    /// <summary>Nodes of the Attribute Graph with an engine resource slot: Engine / Skeletal Mesh and Point Texture.</summary>
    public static bool IsResourceNode(GraphNodeKind kind) => IsMeshNode(kind) || PointAttributeCompilation.IsTextureNode(kind);

    public static GraphSnapshot Apply(GraphSnapshot graph, IRenderResourceBindingContext context)
    {
        return Visit(graph, Array.Empty<Guid>());

        GraphSnapshot Visit(GraphSnapshot current, IReadOnlyList<Guid> path)
        {
            var changed = false;
            var nodes = current.Nodes.Select(node =>
            {
                var updated = node;
                if (IsResourceNode(node.Kind))
                {
                    var mesh = IsMeshNode(node.Kind);
                    var location = mesh ? Location : PointAttributeCompilation.TextureLocation;
                    var legacy = PointSetTable.EffectiveValue(node, location).GetString() ?? "";
                    var resolved = context.ResolvePath(node.Id, location, mesh ? "model" : "texture", legacy, path);
                    if (resolved != legacy)
                        updated = node with
                        {
                            Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != location),
                                new NodeParameterSnapshot(location, "string", JsonSerializer.SerializeToElement(resolved))]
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
