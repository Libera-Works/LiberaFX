using System.Security.Cryptography;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Project;

namespace LiberaFx.Services.Assets;

/// <summary>
/// #180/#184: turns a saved effect into the child graph of an Effect node (EffectNodeSchema). The file is the only
/// source of that content: projects save the node's interface only, and Expand (EffectNodeAssets.Expand.cs) builds the
/// child graph from the file whenever a project is opened, edited or compiled. See docs/design/effect-node.md.
/// </summary>
public static partial class EffectNodeAssets
{
    /// <summary>Effect nodes inside Effect nodes: the copies nest at most this deep (Spawnable Groups nest 12 levels).</summary>
    public const int MaxDepth = 4;
    private static readonly Guid OwnerInputSeed = Guid.Parse("0e7f1a80-6c1d-4a59-9b1e-180000000001");
    private static readonly JsonSerializerOptions SortGroupOptions = new(JsonSerializerDefaults.Web);

    /// <param name="Root">The effect's root graph with its own Effect nodes expanded.</param>
    /// <param name="Revision">A hash of the file and of every effect file it plays (so a change two levels down is
    /// also a new revision).</param>
    /// <param name="Notes">What could not be expanded inside it (a file it plays is missing).</param>
    public sealed record LoadedEffect(string FullPath, GraphSnapshot Root, string Revision, IReadOnlyList<string>? Notes = null);

    /// <summary>The content hash that names a revision of an effect file.</summary>
    public static string Revision(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes).AsSpan(0, 16));

    /// <summary>Reads an effect file and expands the Effect nodes it holds (relative to its own folder).</summary>
    public static LoadedEffect Load(string fullPath) => new EffectFiles().Get(Path.GetFullPath(fullPath), []);

    /// <summary>The link's file: relative paths are under the parent project's folder.</summary>
    public static string ResolvePath(string linkPath, string? parentDirectory) =>
        Path.IsPathRooted(linkPath) || parentDirectory is null
            ? Path.GetFullPath(linkPath)
            : Path.GetFullPath(Path.Combine(parentDirectory, linkPath.Replace('/', Path.DirectorySeparatorChar)));

    /// <summary>How a link stores <paramref name="fullPath"/>: relative to the parent project's folder when it has one.</summary>
    public static string LinkPath(string fullPath, string? parentDirectory) =>
        parentDirectory is null ? Path.GetFullPath(fullPath)
            : Path.GetRelativePath(parentDirectory, fullPath).Replace(Path.DirectorySeparatorChar, '/');

    /// <summary>A new Effect node that plays <paramref name="effect"/>. Refuses an effect that contains the parent
    /// (<paramref name="parentPath"/> / <paramref name="parentAssetId"/>), directly or through its own Effect nodes.</summary>
    public static GraphNodeSnapshot CreateNode(LoadedEffect effect, string? parentPath, Guid? parentAssetId,
        double x, double y, Guid? id = null)
    {
        var nodeId = id ?? Guid.NewGuid();
        var parentDirectory = parentPath is null ? null : Path.GetDirectoryName(Path.GetFullPath(parentPath));
        var link = new EffectNodeSchema.Link(LinkPath(effect.FullPath, parentDirectory), effect.Root.AssetId ?? Guid.Empty,
            effect.Revision);
        var definition = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
        var node = new GraphNodeSnapshot(nodeId, definition.Kind, Path.GetFileNameWithoutExtension(effect.FullPath), x, y,
            definition.PortType, definition.PortCategory);
        return Refresh(node, link, effect, parentPath, parentAssetId);
    }

    /// <summary>The node with its copy rebuilt from <paramref name="effect"/> and its link at that revision.</summary>
    public static GraphNodeSnapshot Refresh(GraphNodeSnapshot node, EffectNodeSchema.Link link, LoadedEffect effect,
        string? parentPath, Guid? parentAssetId)
    {
        RejectCycle(effect, parentPath, parentAssetId);
        var template = ToTemplate(effect.Root, node.Id, Path.GetFileNameWithoutExtension(effect.FullPath));
        var parameters = EffectNodeSchema.WithLink(node.Parameters, link with
        {
            Revision = effect.Revision, AssetId = effect.Root.AssetId ?? link.AssetId
        }).Where(item => item.Id != DrawOrder.ScopeGroupsParameterId && item.Id != DrawLevels.ScopeParameterId).ToList();
        if (effect.Root.SortGroups is { Count: > 0 } groups)
            parameters.Add(new(DrawOrder.ScopeGroupsParameterId, "string",
                JsonSerializer.SerializeToElement(JsonSerializer.Serialize(groups, SortGroupOptions))));
        // #146/#185: the effect's LOD bands become the copy's scope settings, as its Sort Groups do.
        if (DrawLevels.SerializeScope(effect.Root.LodLevels) is { Length: > 0 } lodLevels)
            parameters.Add(new(DrawLevels.ScopeParameterId, "string", JsonSerializer.SerializeToElement(lodLevels)));
        return node with { ChildGraph = template, Parameters = parameters.AsReadOnly() };
    }

    /// <summary>Copies an effect's root graph into an Effect node's child graph (ids derived from the node id, so the
    /// same file always gives the same copy for the same node).</summary>
    public static GraphSnapshot ToTemplate(GraphSnapshot root, Guid nodeId, string effectName)
    {
        root = PreviewMotionGraph.Strip(root);
        // #369: cards inside groups become pins like those of the root. Global cards (#290) and Current Camera stay in the
        // copy: the effect that is played in the end brings them to its root (InnerGameIoLowering).
        // A GPU particle's jump inputs take the effect's Owner Discontinuity here, as they do at the root when it compiles.
        root = LiberaFx.Converter.Cpu.GpuDiscontinuityLowering.WirePorts(InnerGameIoLowering.LiftPins(LiberaFx.Converter.Cpu.LocalFieldLowering.LiftInputs(GlobalGameIoLowering.Refresh(root, out _))));
        var definitions = GraphNodeDefinition.All.ToDictionary(item => item.Kind);
        // #377: a Field, Attribute or Topology graph stays in the copy; its names are the copy's own (EffectNodeSchema.EachEffect).
        var removed = root.Nodes.Where(node => GraphLayers.IsLayer(node.Kind) && node.ChildGraph is not { Nodes.Count: > 0 } && GraphLayers.ReadTags(node).Count == 0)
            .Select(node => node.Id).ToHashSet();
        var renamed = new Dictionary<Guid, GraphNodeSnapshot>();
        var names = new HashSet<string>(StringComparer.Ordinal);
        var values = new Dictionary<Guid, GraphNodeSnapshot>(); // the pin with a Signal's value
        var positions = new Dictionary<Guid, GraphNodeSnapshot>(); // the pin with an Output Signal's position, when it has one (#290)
        foreach (var node in root.Nodes)
        {
            if (removed.Contains(node.Id) || !GameIoSchema.IsNode(node.Kind) || GameIoSchema.IsInstanceNode(node.Kind) ||
                node.Kind.Value is "OwnerMatrix" or "CurrentCamera" || GlobalGameIoCard.IsGlobal(node))
                continue;
            var name = GameIoName(node);
            var kind = node.Kind.Value switch
            {
                "InputSignal" => "SpawnInputSignal",
                "OutputSignal" => "SpawnOutputSignal",
                "InputProperty" => SpawnKind("SpawnInput", GameIoSchema.Effective(definitions[node.Kind], node.Parameters).PortType, effectName, name),
                "OutputProperty" => SpawnKind("SpawnOutput", GameIoSchema.Effective(definitions[node.Kind], node.Parameters).PortType, effectName, name),
                _ => null
            };
            if (kind is null) continue;
            if (!names.Add((kind.StartsWith("SpawnInput", StringComparison.Ordinal) ? "in:" : "out:") + name))
                throw new InvalidDataException($"Effect '{effectName}' has two Game I/O ports named '{name}'.");
            var target = definitions.Values.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
            IReadOnlyList<NodeParameterSnapshot>? parameters = kind.StartsWith("SpawnInput", StringComparison.Ordinal) &&
                kind != "SpawnInputSignal"
                ? [new("bindingMode", "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65", JsonSerializer.SerializeToElement(1))]
                : null;
            // #424: without a wire the pin gives what the property starts with.
            if (GameIoSchema.InitialValue(node) is { } initial && target.Parameters.FirstOrDefault(item => item.Id == "value") is { } start)
                parameters = [new(start.Id, start.Type, initial.Clone()), .. parameters ?? []];
            if (GameIoSchema.SignalValueType(definitions[node.Kind], node.Parameters) is { } type)
            {
                // A Signal's value is a pin beside it: live on the way in, sent with the Signal on the way out.
                var input = node.Kind == GraphNodeKind.InputSignal;
                var pin = definitions.Values.Single(item => item.Namespace == "LiberaFx" && item.TypeName == SpawnKind(input ? "SpawnInput" : "SpawnOutput", type, effectName, name));
                if (!input) parameters = [InnerGameIoLowering.PairMark(node.Id)];
                values[node.Id] = new(GameIoSchema.SignalValueNodeId(node.Id), pin.Kind, name + ": value", node.X, node.Y + 80, pin.PortType, pin.PortCategory,
                    Parameters: [input ? new("bindingMode", "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65", JsonSerializer.SerializeToElement(1)) : InnerGameIoLowering.PairMark(node.Id),
                        .. GameIoSchema.HoldsWorldPosition(node) ? [EffectPlaceLowering.WorldMark] : Array.Empty<NodeParameterSnapshot>()]);
            }
            if (node.Kind == GraphNodeKind.OutputSignal && InnerGameIoLowering.IsPlaced(root, node))
            {
                var pin = definitions.Values.Single(item => item.Namespace == "LiberaFx" && item.TypeName == SpawnKind("SpawnOutput", "FloatX3", effectName, name));
                parameters = [InnerGameIoLowering.PairMark(node.Id)];
                positions[node.Id] = new(GameIoSchema.SignalPositionNodeId(node.Id), pin.Kind, name + ": position", node.X, node.Y + 160,
                    pin.PortType, pin.PortCategory, Parameters: [.. parameters, EffectPlaceLowering.WorldMark]);
            }
            if (kind is not ("SpawnInputSignal" or "SpawnOutputSignal") && GameIoSchema.HoldsWorldPosition(node))
                parameters = [.. parameters ?? [], EffectPlaceLowering.WorldMark]; // #396
            renamed[node.Id] = node with
            {
                Kind = target.Kind, Name = name, PortType = target.PortType, PortCategory = target.PortCategory,
                Parameters = parameters
            };
        }
        var ownerDefinition = definitions.Values.Single(item => item.TypeName == "SpawnInputMatrix");
        var owner = new GraphNodeSnapshot(OwnerInputSeed, ownerDefinition.Kind, EffectNodeSchema.MatrixInputName, -400, 0,
            ownerDefinition.PortType, ownerDefinition.PortCategory, Parameters:
            [
                new("bindingMode", "enum:c06d13eb-4717-411e-ae92-92ea8ee57b65", JsonSerializer.SerializeToElement(1)),
                new(EffectNodeSchema.OwnerParameterId, "bool", JsonSerializer.SerializeToElement(true))
            ]);
        var nodes = new List<GraphNodeSnapshot> { owner };
        nodes.AddRange(root.Nodes.Where(node => !removed.Contains(node.Id))
            .Select(node => renamed.GetValueOrDefault(node.Id) ?? node));
        nodes.AddRange(values.Values);
        nodes.AddRange(positions.Values);
        var valueIds = values.Values.Select(node => node.Id).ToHashSet();
        var edges = root.Connections.Where(edge => !removed.Contains(edge.SourceNodeId) && !removed.Contains(edge.TargetNodeId))
            .Select(edge => edge.SourcePortId == "value" && values.TryGetValue(edge.SourceNodeId, out var value)
                ? edge with { SourceNodeId = value.Id } : edge)
            .Select(edge => edge.TargetPortId == "value" && values.TryGetValue(edge.TargetNodeId, out var value)
                ? edge with { TargetNodeId = value.Id, TargetPortId = "a" } : edge)
            .Select(edge => edge.TargetPortId == InnerGameIoLowering.PositionPort && positions.TryGetValue(edge.TargetNodeId, out var position)
                ? edge with { TargetNodeId = position.Id, TargetPortId = "a" } : edge)
            .Select(edge => edge with
            {
                // A Spawn Input has one unnamed output; a Group Output's value pin is "a".
                SourcePortId = renamed.TryGetValue(edge.SourceNodeId, out var source) &&
                    SpawnableGroupSchema.IsInput(source.Kind) || valueIds.Contains(edge.SourceNodeId) ? null : edge.SourcePortId,
                TargetPortId = renamed.TryGetValue(edge.TargetNodeId, out var target) &&
                    SpawnableGroupSchema.IsOutput(target.Kind) ? "a" : edge.TargetPortId
            }).ToList();
        // Signals of groups bring their positions; the others of the same card are sent from the effect's own place.
        var alone = positions.Where(item =>
        {
            var places = root.Connections.Where(edge => edge.TargetNodeId == item.Key && edge.TargetPortId == InnerGameIoLowering.PositionPort).ToArray();
            return places.All(edge => InnerGameIoLowering.ComesFromSpawnable(root, edge)) &&
                root.Connections.Count(edge => edge.TargetNodeId == item.Key && edge.TargetPortId == "signal") > places.Length;
        }).Select(item => item.Value.Id).ToArray();
        if (alone.Length > 0)
        {
            var place = InnerGameIoLowering.PositionOf(owner, nodes, edges);
            edges.AddRange(alone.Select(id => place with { TargetNodeId = id, TargetPortId = "a" }));
        }
        var template = new GraphSnapshot(nodes.AsReadOnly(), edges)
        {
            AutoDestroyWhenIdle = true,
            // #369: a Life Time ends the effect whatever the switch says, and the node then ends as the effect does.
            EndWhenIdle = root.AutoDestroyWhenIdle || root.Nodes.Any(node => node.Kind.Value == "LifeTime"),
            WarmupTime = root.WarmupTime,
            WarmupFps = root.WarmupFps,
            RenderView = root.RenderView
        };
        var copy = GroupCompilationResolver.Clone(GroupCompilationResolver.KeepChance(template), nodeId, out var ids);
        return copy with { ResourceIdentities = RemapResources(root.ResourceIdentities, ids) };
    }

    /// <param name="UpdateAvailable">The file (or an effect it plays) changed since the node was expanded; the editor
    /// takes it when you return to the document, or with Update.</param>
    public sealed record EffectStatus(Guid NodeId, string Name, string FullPath, bool Missing, bool UpdateAvailable,
        string? Error);

    /// <summary>Each Effect node in <paramref name="graph"/> (any depth) and how its expanded content compares with its
    /// file.</summary>
    public static IReadOnlyList<EffectStatus> Statuses(GraphSnapshot graph, string? parentPath)
    {
        var directory = parentPath is null ? null : Path.GetDirectoryName(Path.GetFullPath(parentPath));
        var files = new EffectFiles();
        var result = new List<EffectStatus>();
        void Visit(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                if (EffectNodeSchema.TryRead(node) is { } link)
                {
                    var full = ResolvePath(link.Path, directory);
                    string? revision = null, error = null;
                    if (!File.Exists(full)) error = $"The file '{full}' was not found.";
                    else
                    {
                        try { revision = files.Get(full, parentPath is null ? [] : [Path.GetFullPath(parentPath)]).Revision; }
                        catch (Exception exception) when (exception is InvalidDataException or IOException or UnauthorizedAccessException or JsonException)
                        { error = exception.Message; }
                    }
                    result.Add(new(node.Id, node.Name, full, !File.Exists(full),
                        revision is not null && revision != link.Revision, error));
                }
                else if (node.ChildGraph is { } child) Visit(child);
            }
        }
        Visit(graph);
        return result;
    }

    /// <summary>Compile only: the copy an Effect node's template body is built from. The first Effect node of a file
    /// and revision keeps its own copy and records it in <paramref name="bodies"/>; a later one whose copy is the same
    /// (ids aside) gets that copy, and <paramref name="ids"/> maps its own node ids to the shared copy's, so the
    /// template's ports and routes can name the shared nodes. Copies holding Spawnable Groups keep their own.</summary>
    public static GraphSnapshot BodyFor(GraphNodeSnapshot node, Dictionary<string, GraphSnapshot> bodies,
        out IReadOnlyDictionary<Guid, Guid>? ids)
    {
        ids = null;
        var child = node.ChildGraph!;
        if (EffectNodeSchema.Read(node) is not { } link || HasScopes(child)) return child;
        if (!link.IsExpanded) RequireExpanded(new GraphSnapshot([node], []));
        var key = (link.AssetId != Guid.Empty ? link.AssetId.ToString("N") : link.Path) + "|" + link.Revision;
        if (!bodies.TryGetValue(key, out var body))
        {
            bodies[key] = child;
            return child;
        }
        if (!GraphSnapshot.EquivalentIgnoringIds(child, body, ignorePlaces: true)) return child;
        var map = new Dictionary<Guid, Guid>();
        void Map(GraphSnapshot from, GraphSnapshot to)
        {
            for (var index = 0; index < from.Nodes.Count; index++)
            {
                map[from.Nodes[index].Id] = to.Nodes[index].Id;
                if (from.Nodes[index].ChildGraph is { } inner) Map(inner, to.Nodes[index].ChildGraph!);
            }
        }
        Map(child, body);
        ids = map;
        return body;
    }

    private static bool HasScopes(GraphSnapshot graph) => graph.Nodes.Any(node =>
        node.Kind == GraphNodeKind.SpawnableGroup || node.ChildGraph is { } inner && HasScopes(inner));

    /// <summary>A parent graph whose connections to <paramref name="before"/>'s pins now name the matching pins of
    /// <paramref name="after"/> (the same Game I/O name). Connections to pins the file no longer has are dropped
    /// and listed in <paramref name="dropped"/>.</summary>
    public static IReadOnlyList<GraphConnectionSnapshot> RemapConnections(GraphNodeSnapshot before, GraphNodeSnapshot after,
        IEnumerable<GraphConnectionSnapshot> connections, out IReadOnlyList<string> dropped)
    {
        var oldKeys = Boundaries(before.ChildGraph).ToDictionary(item => item.Port, item => item.Key);
        var newPorts = Boundaries(after.ChildGraph).ToDictionary(item => item.Key, item => item.Port);
        var lost = new List<string>();
        string? Map(string? port)
        {
            if (port is null || !oldKeys.TryGetValue(port, out var key)) return port;
            if (newPorts.TryGetValue(key, out var mapped)) return mapped;
            lost.Add(key[(key.IndexOf(':') + 1)..]);
            return null;
        }
        var result = new List<GraphConnectionSnapshot>();
        foreach (var edge in connections)
        {
            if (edge.TargetNodeId == before.Id && oldKeys.ContainsKey(edge.TargetPortId ?? ""))
            {
                if (Map(edge.TargetPortId) is { } port) result.Add(edge with { TargetNodeId = after.Id, TargetPortId = port });
            }
            else if (edge.SourceNodeId == before.Id && oldKeys.ContainsKey(edge.SourcePortId ?? ""))
            {
                if (Map(edge.SourcePortId) is { } port) result.Add(edge with { SourceNodeId = after.Id, SourcePortId = port });
            }
            else result.Add(edge);
        }
        dropped = lost.Distinct(StringComparer.Ordinal).ToArray();
        return result;
    }

    private static IEnumerable<(string Key, string Port)> Boundaries(GraphSnapshot? template)
    {
        foreach (var node in template?.Nodes ?? [])
        {
            if (SpawnableGroupSchema.IsInput(node.Kind) || SpawnableGroupSchema.IsSignalInput(node.Kind))
                yield return (EffectNodeSchema.BoundaryKey(node), SpawnableGroupSchema.PortId(node.Id));
            else if (SpawnableGroupSchema.IsOutput(node.Kind) || SpawnableGroupSchema.IsSignalOutput(node.Kind))
                yield return (EffectNodeSchema.BoundaryKey(node), SpawnableGroupSchema.OutputPortId(node.Id));
        }
    }

    /// <summary>Refuses an effect that is the parent, or that plays the parent through its own Effect nodes.</summary>
    public static void RejectCycle(LoadedEffect effect, string? parentPath, Guid? parentAssetId)
    {
        var parentFull = parentPath is null ? null : Path.GetFullPath(parentPath);
        void Check(string path, Guid? assetId, string name)
        {
            if (parentFull is not null && string.Equals(path, parentFull, StringComparison.OrdinalIgnoreCase) ||
                parentAssetId is { } parent && parent != Guid.Empty && assetId == parent)
                throw CycleError($"Effect '{name}' plays this effect, so it cannot be placed in it (an effect cannot contain itself).");
        }
        Check(effect.FullPath, effect.Root.AssetId, Path.GetFileNameWithoutExtension(effect.FullPath));
        var directory = Path.GetDirectoryName(effect.FullPath);
        void Visit(GraphSnapshot graph, int depth)
        {
            foreach (var node in graph.Nodes)
            {
                if (EffectNodeSchema.TryRead(node) is { } link)
                {
                    if (depth >= MaxDepth)
                        throw new InvalidDataException($"Effect '{Path.GetFileNameWithoutExtension(effect.FullPath)}' nests Effect nodes more than {MaxDepth} deep.");
                    Check(ResolvePath(link.Path, directory), link.AssetId == Guid.Empty ? null : link.AssetId, node.Name);
                    if (node.ChildGraph is { } nested) Visit(nested, depth + 1);
                }
                else if (node.ChildGraph is { } child) Visit(child, depth);
            }
        }
        Visit(effect.Root, 1);
    }

    private static string SpawnKind(string prefix, string portType, string effectName, string name) => portType switch
    {
        "Float" => prefix + "Float",
        "Bool" => prefix + "Bool",
        "FloatX2" => prefix + "Vector2",
        "FloatX3" => prefix + "Vector3",
        "FloatX4" => prefix + "Vector4",
        "Color" => prefix + "Color",
        "Matrix" => prefix + "Matrix",
        _ => throw new InvalidDataException($"Effect '{effectName}': Game I/O '{name}' ({portType}) cannot become an Effect node pin.")
    };

    private static string GameIoName(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(item => item.Id == "name")?.Value is { ValueKind: JsonValueKind.String } value &&
        value.GetString() is { Length: > 0 } text ? text : node.Name;

    // The effect's own resource uses, re-keyed to the copy's node ids; ResourceIdentityExport.MergeEmbedded adds them
    // (and the effect's resources and engine bindings) under the Effect node when a package is exported.
    private static ResourceIdentityDocument? RemapResources(ResourceIdentityDocument? document, IReadOnlyDictionary<Guid, Guid> ids)
    {
        if (document is null || document.Uses.Count == 0 && document.ParameterUses.Count == 0) return null;
        Guid Map(Guid id) => ids.TryGetValue(id, out var mapped) ? mapped : id;
        IReadOnlyList<Guid>? MapPath(IReadOnlyList<Guid>? path) => path?.Select(Map).ToArray();
        return document with
        {
            Uses = document.Uses.Select(use => use with { NodeId = Map(use.NodeId), InstancePath = MapPath(use.InstancePath) }).ToArray(),
            ParameterUses = document.ParameterUses.Select(use => use with { NodeId = Map(use.NodeId), InstancePath = MapPath(use.InstancePath) }).ToArray()
        };
    }
}
