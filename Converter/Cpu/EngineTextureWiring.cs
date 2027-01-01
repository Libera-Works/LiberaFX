using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;

namespace LiberaFx.Converter.Cpu;

// #97 Engine Texture (docs/design/engine-resources.md): an Engine Texture wired into a texture parameter pin of a
// render node (an Engine Material's, a renderer's material) gives that parameter its texture. Before compiling, the
// parameter takes the node's value and the slot texture:<parameter> takes the node's resource (its per-engine
// assets); the Engine Texture nodes and their wires then go away, so runtimes see plain texture parameters.
// #647: on a texture pin of a Procedural Material it stays a node, as a Procedural Texture does: a resource of the package with a path.
public static class EngineTextureWiring
{
    public const string Kind = "EngineTexture";
    public const string Port = "Texture";

    public static bool IsEngineTexture(GraphNodeKind kind) => GraphNodeDefinition.Find(kind)?.TypeName == Kind;

    /// <summary>The place of an Engine Texture's resource, per engine.</summary>
    public const string Location = "assetPath";

    public static bool Contains(GraphSnapshot graph) => graph.Nodes.Any(node =>
        IsEngineTexture(node.Kind) || node.ChildGraph is { } child && Contains(child));

    /// <summary>The texture of a node that stays one (#647), for the engine of <paramref name="resources"/>.</summary>
    internal static string Path(GraphNodeSnapshot node, IReadOnlyList<Guid> scope, IRenderResourceBindingContext? resources)
    {
        var own = node.Parameters?.FirstOrDefault(item => item.Id == Location)?.Value.GetString() ?? "";
        var path = (resources?.ResolvePath(node.Id, Location, "texture", own, resources.GetInstancePath(node.Id, scope)) ?? own).Trim();
        if (path.Length == 0) throw new InvalidDataException($"The Engine Texture '{node.Name}' has no texture, and a Procedural Material reads it. Choose one on the node.");
        if (Encoding.UTF8.GetByteCount(path) > 1024 || path.Contains('\0')) throw new InvalidDataException($"The Engine Texture '{node.Name}' has a path of more than 1024 bytes.");
        return path;
    }

    public static GraphSnapshot Apply(GraphSnapshot graph)
    {
        var (applied, document) = Apply(graph, graph.ResourceIdentities);
        return ReferenceEquals(applied, graph) ? graph : applied with { ResourceIdentities = document };
    }

    public static (GraphSnapshot Graph, ResourceIdentityDocument? Document) Apply(GraphSnapshot graph, ResourceIdentityDocument? document)
    {
        if (!Contains(graph)) return (graph, document);
        var uses = document?.Uses.ToList();
        var root = Visit(graph, Array.Empty<Guid>());
        var result = document is null || uses is null ? null : document with { Uses = uses.ToArray() };
        return (root, result);

        GraphSnapshot Visit(GraphSnapshot current, IReadOnlyList<Guid> path)
        {
            var scope = ResourceIdentityScope.Key(path);
            var textures = current.Nodes.Where(node => IsEngineTexture(node.Kind)).ToDictionary(node => node.Id);
            var materials = current.Nodes.Where(node => ProceduralResourceSchema.Name(node.Kind) == "ProceduralMaterial").Select(node => node.Id).ToHashSet();
            // The pin of a Point Texture reads the numbers of a Procedural Texture: its compiler refuses an Engine Texture there.
            bool OnMaterial(GraphConnectionSnapshot edge) => textures.ContainsKey(edge.SourceNodeId) &&
                (materials.Contains(edge.TargetNodeId) || edge.TargetPortId == "proceduralTexture");
            var kept = current.Connections.Where(OnMaterial).Select(edge => edge.SourceNodeId).ToHashSet();
            var nodes = new List<GraphNodeSnapshot>();
            foreach (var node in current.Nodes)
            {
                if (textures.ContainsKey(node.Id))
                {
                    if (kept.Contains(node.Id)) nodes.Add(node);
                    continue;
                }
                var updated = node;
                foreach (var edge in current.Connections.Where(edge => edge.TargetNodeId == node.Id && edge.TargetPortId is not null &&
                             textures.ContainsKey(edge.SourceNodeId) && !OnMaterial(edge)))
                {
                    var texture = textures[edge.SourceNodeId];
                    var parameter = edge.TargetPortId!;
                    var value = texture.Parameters?.FirstOrDefault(item => item.Id == Location)?.Value.Clone()
                        ?? JsonSerializer.SerializeToElement("");
                    updated = updated with
                    {
                        Parameters = [.. (updated.Parameters ?? []).Where(item => item.Id != parameter), new NodeParameterSnapshot(parameter, "string", value)]
                    };
                    if (uses is null) continue;
                    var location = "texture:" + parameter;
                    uses.RemoveAll(use => use.NodeId == node.Id && use.Location == location && ResourceIdentityScope.Key(use.InstancePath) == scope);
                    if (uses.FirstOrDefault(use => use.NodeId == texture.Id && use.Location == Location &&
                            ResourceIdentityScope.Key(use.InstancePath) == scope) is { } source)
                        uses.Add(new ResourceUse(node.Id, location, source.ResourceId, path.Count == 0 ? null : path.ToArray()));
                }
                if (updated.ChildGraph is { } child)
                    updated = updated with { ChildGraph = Visit(child, ResourceIdentityScope.Child(path, updated.Id)) };
                nodes.Add(updated);
            }
            uses?.RemoveAll(use => textures.ContainsKey(use.NodeId) && !kept.Contains(use.NodeId) && ResourceIdentityScope.Key(use.InstancePath) == scope);
            return current with
            {
                Nodes = nodes,
                Connections = current.Connections.Where(edge => OnMaterial(edge) || !textures.ContainsKey(edge.SourceNodeId) && !textures.ContainsKey(edge.TargetNodeId)).ToArray(),
                ExposedItems = current.ExposedItems?.Where(item => item.Targets.All(target => !textures.ContainsKey(target.NodeId) || kept.Contains(target.NodeId))).ToArray()
            };
        }
    }
}
