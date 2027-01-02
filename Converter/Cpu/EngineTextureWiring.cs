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

    /// <summary>The choices of the card (#423). What a Procedural Material reads that way is a part of its program, so the engines only hand over the texture.</summary>
    public const string Edge = "edge", ReadAs = "readAs", Stop = "stop", NormalMap = "normalMap", NormalMapGreenUp = "normalMapGreenUp";

    // Beside the slot of a Texture or a Sprite Flipbook node, as for the picture of a fluid: the kind, and then how it is read.
    private const float EnginePicture = 3;
    private const int ReadingAt = FluidPicture.KindAt + 1;
    private const float Stops = 1, IsNormalMap = 2, GreenUp = 4; // PixelInterpreter.lsl, `reading`

    /// <summary>How the steps of a picture node read its slot.</summary>
    internal static float Reading(float[] values) => values[FluidPicture.KindAt] == EnginePicture ? values[ReadingAt] : 0;

    private static float Reading(GraphNodeSnapshot texture)
    {
        string Choice(string id) => texture.Parameters?.FirstOrDefault(item => item.Id == id)?.Value.GetString() ?? "";
        return (Choice(Edge) == Stop ? Stops : 0) + Choice(ReadAs) switch { NormalMap => IsNormalMap, NormalMapGreenUp => IsNormalMap + GreenUp, _ => 0 };
    }

    /// <summary>The compiled recipe of a material in which each node that reads an Engine Texture knows how.</summary>
    internal static ProceduralRecipe Mark(ProceduralRecipe recipe, IReadOnlyList<ProceduralPixelCompilation.ReadTexture> read, IReadOnlyDictionary<Guid, GraphNodeSnapshot> nodes)
    {
        var readings = read.Where(texture => texture is { Producer: { } id, Output: null } && IsEngineTexture(nodes[id].Kind))
            .SelectMany(texture => texture.Readers.Select(reader => (reader.Id, Reading: Reading(nodes[texture.Producer!.Value])))).Where(item => item.Reading != 0)
            .ToDictionary(item => item.Id, item => item.Reading);
        return readings.Count == 0 ? recipe : recipe with
        {
            Operations = [.. recipe.Operations.Select(op =>
            {
                if (!readings.TryGetValue(op.Id, out var reading)) return op;
                var values = op.Values.ToArray();
                (values[FluidPicture.KindAt], values[ReadingAt]) = (EnginePicture, reading);
                return op with { Values = values };
            })]
        };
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
                    if (Reading(texture) != 0)
                        throw new InvalidDataException($"The Engine Texture '{texture.Name}' stops at its edge or is read as a normal map, and only a Procedural Material reads it that way. " +
                            $"'{node.Name}' reads it as the engine's own material does: choose Repeat and Colour on the Engine Texture.");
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
