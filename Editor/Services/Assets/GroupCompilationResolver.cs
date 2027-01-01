using System.Security.Cryptography;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Assets;

/// <summary>
/// Expands linked groups to their latest library revision (shared-libraries.md §1.2). The standard modules are always
/// known, as in the editor: the files of Editor/Assets/Modules, the ones made in code and the registered ones (#331). When the
/// same id is in more than one library, equal content is accepted and different content stops the build.
/// </summary>
/// <param name="standard">The standard modules; null = the shipped ones. The editor passes its own, which also holds
/// the modules registered while it runs.</param>
public sealed class GroupCompilationResolver(IReadOnlyList<GroupAssetLibrary> libraries, bool useEmbedded = false,
    StandardGroupAssetLibrary? standard = null)
{
    private sealed record Source(Func<Guid, GroupAsset> Load, Func<Guid, long, GroupAsset> LoadRevision);

    private readonly StandardGroupAssetLibrary _standard = standard ?? new StandardGroupAssetLibrary();
    private Source[]? _sources;
    private IReadOnlyList<Source> Sources => _sources ??=
        [.. libraries.Select(library => new Source(library.Load, library.LoadRevision)), new(_standard.Load, _standard.LoadRevision)];
    private IEnumerable<string> Directories =>
        libraries.Select(library => library.LibraryDirectory).Append(_standard.LibraryDirectory);
    private readonly Dictionary<Guid, GroupAsset> _assets = [];

    /// <summary>#180/#184: what the last Resolve noted about Effect nodes (a file found again by its asset id).</summary>
    public IReadOnlyList<string> EffectNotes { get; private set; } = [];

    /// <param name="projectPath">#184: the compiled project's file. With it, every Effect node is expanded from its
    /// file (EffectNodeAssets.Expand), relative to the project's folder; without it, the graph must already be expanded
    /// (the editor's). An Effect node whose file is missing stops the build.</param>
    public GraphSnapshot Resolve(GraphSnapshot graph, string? projectPath = null)
    {
        GraphValidator.Validate(graph);
        _assets.Clear();
        EffectNotes = [];
        if (projectPath is not null)
        {
            graph = EffectNodeAssets.Expand(graph, projectPath, graph.AssetId, new EffectNodeAssets.EffectFiles(), out var notes);
            EffectNotes = notes;
        }
        EffectNodeAssets.RequireExpanded(graph);
        var result = ResolveGraph(graph, new HashSet<Guid>(), 0);
        // #227: linked Sprite Animations take their latest library revision (shared-libraries.md §1.2); with the
        // embedded copies the renderers keep what they hold.
        if (!useEmbedded)
            result = Sprite.SpriteAnimationLibrary.Resolve(result,
                Sprite.SpriteAnimationLibrary.Loader(Directories));
        // #215: Point Set library readers too.
        if (!useEmbedded)
            result = PointSets.PointSetLibrary.Resolve(result,
                PointSets.PointSetLibrary.Loader(Directories));
        GraphValidator.Validate(result);
        return result;
    }

    private GraphSnapshot ResolveGraph(GraphSnapshot graph, HashSet<Guid> ancestors, int depth)
    {
        if (depth > 12) throw new InvalidDataException("The graph hierarchy is too deep.");
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes)
        {
            if (node.ChildGraph is null) { nodes.Add(node); continue; }
            if (!useEmbedded && node.GroupAsset is { } reference)
            {
                if (!ancestors.Add(reference.Id))
                    throw new InvalidDataException($"Cyclic linked group asset: {reference.Id}.");
                try
                {
                    var asset = Load(reference.Id);
                    if (node.GroupOverrides is { Count: > 0 } && asset.Revision != reference.Revision)
                        throw new InvalidDataException($"Linked group '{node.Name}' has values of its own and its library has a newer version ({reference.Revision} -> {asset.Revision}). " +
                            "Open the project in the editor, take the update in the window \"Group updates available\" and save the project.");
                    var content = AloneIdOf(node) is { } alone ? KeepChance(asset.Graph, alone) : asset.Graph;
                    var child = ResolveGraph(Clone(content, node.Id), ancestors, depth + 1);
                    nodes.Add(node with
                    {
                        ChildGraph = child,
                        GroupAsset = new(asset.Id, asset.Revision, asset.Locked)
                    });
                }
                finally { ancestors.Remove(reference.Id); }
            }
            else
            {
                var child = ResolveGraph(node.ChildGraph, ancestors, depth + 1);
                // #360: the cards of a kernel name the pins of the groups in the GPU Particle's graph.
                nodes.Add(GpuKernelGroups.MapPins(node with { ChildGraph = child }, (group, pin, output) =>
                    node.ChildGraph.Nodes.FirstOrDefault(item => item.Id == group) is { } original
                        ? MapBoundary(original, child.Nodes.First(item => item.Id == group), pin, output) : pin));
            }
        }
        string? MapEnd(Guid nodeId, string? port, bool output) =>
            MapBoundary(graph.Nodes.First(node => node.Id == nodeId), nodes.First(node => node.Id == nodeId), port, output);
        string? MapBoundary(GraphNodeSnapshot original, GraphNodeSnapshot resolved, string? port, bool output)
        {
            if (useEmbedded || port is null or "spawn" or "then" or "destroy") return port;
            var kind = original.Kind;
            if ((kind != GraphNodeKind.SpawnableGroup && kind != GraphNodeKind.GraphGroup) ||
                original.GroupAsset is null || original.ChildGraph is null)
                return port;
            bool IsBoundary(GraphNodeSnapshot node) => kind == GraphNodeKind.GraphGroup
                ? output ? GroupBoundarySchema.IsOutput(node.Kind) : GroupBoundarySchema.IsInput(node.Kind)
                : output ? SpawnableGroupSchema.IsOutput(node.Kind) : SpawnableGroupSchema.IsInput(node.Kind);
            string Port(Guid id) => kind == GraphNodeKind.GraphGroup
                ? output ? GroupBoundarySchema.OutputPortId(id) : GroupBoundarySchema.InputPortId(id)
                : output ? SpawnableGroupSchema.OutputPortId(id) : SpawnableGroupSchema.PortId(id);
            var input = original.ChildGraph.Nodes.FirstOrDefault(node =>
                IsBoundary(node) && Port(node.Id) == port);
            if (input is null) return port;
            var baseline = LoadRevision(original.GroupAsset.Id, original.GroupAsset.Revision).Graph;
            var source = baseline.Nodes.FirstOrDefault(node => node.Id == input.Id && IsBoundary(node));
            if (source is null)
            {
                var (asShipped, asSaved) = (GraphSnapshot.WithoutArrangement(baseline), GraphSnapshot.WithoutArrangement(original.ChildGraph));
                var index = asSaved.Nodes.ToList().FindIndex(node => node.Id == input.Id);
                if (index >= 0 && GraphSnapshot.EquivalentIgnoringIds(asShipped, asSaved)) source = asShipped.Nodes[index];
            }
            if (source is null || !IsBoundary(source))
                throw Outdated(original, input.Name);
            var derived = DeriveId(original.Id, source.Id);
            if (!resolved.ChildGraph!.Nodes.Any(node => node.Id == derived && IsBoundary(node)))
                throw Outdated(original, input.Name);
            return Port(derived);
        }
        var connections = graph.Connections.Select(connection => connection with
        {
            TargetPortId = MapEnd(connection.TargetNodeId, connection.TargetPortId, false),
            SourcePortId = MapEnd(connection.SourceNodeId, connection.SourcePortId, true)
        }).ToArray();
        return graph with { Nodes = nodes.AsReadOnly(), Connections = connections };
    }

    /// <summary>The copy in the project is not the group of today, and a wire ends at a pin that only the copy has.</summary>
    private InvalidDataException Outdated(GraphNodeSnapshot card, string pin) => new(LiberaFx.Services.Settings.HostTexts.Get("Messages.Error.LinkedGroupOutdated",
        "The card '{0}' was saved with an older form of the group '{1}', and its pin '{2}' cannot be matched. Delete the card, place '{1}' again, wire it and save the project.",
        card.Name, Load(card.GroupAsset!.Id).Name, pin));

    private GroupAsset Load(Guid id)
    {
        if (_assets.TryGetValue(id, out var cached)) return cached;
        GroupAsset? found = null;
        foreach (var library in Sources)
        {
            GroupAsset candidate;
            try { candidate = library.Load(id); }
            catch (FileNotFoundException) { continue; }
            catch (DirectoryNotFoundException) { continue; }
            if (found is not null &&
                (found.Revision != candidate.Revision || !GraphSnapshot.ContentEquals(GraphSnapshot.WithoutArrangement(found.Graph), GraphSnapshot.WithoutArrangement(candidate.Graph))))
                throw new InvalidDataException($"Multiple group libraries contain conflicting asset {id}.");
            found = candidate;
        }
        if (found is null)
            throw new InvalidDataException($"Latest group asset {id} was not found. Configure --groups, or explicitly use --embedded-groups for frozen versions.");
        _assets.Add(id, found);
        return found;
    }

    private GroupAsset LoadRevision(Guid id, long revision)
    {
        foreach (var library in Sources)
        {
            try { return library.LoadRevision(id, revision); }
            catch (FileNotFoundException) { }
            catch (DirectoryNotFoundException) { } // not in this library: try the next one
        }
        throw new InvalidDataException($"Group asset {id} revision {revision} was not found.");
    }

    /// <summary>In an effect's copy: the id that the card of a linked group has when the effect plays alone.</summary>
    private const string AloneIdParameter = "aloneId";

    private static Guid? AloneIdOf(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(item => item.Id == AloneIdParameter)?.Value is { ValueKind: System.Text.Json.JsonValueKind.String } value ? value.GetGuid() : null;

    /// <summary>
    /// #506: what a Random node draws comes from its id, and a copy has other ids. So before an effect is copied its Random nodes get the
    /// number that they have when it plays alone, and its linked groups, whose content is read from the library later, keep their id of then.
    /// </summary>
    /// <param name="scope">The id alone of the linked group whose content this is; null for the content of an effect's file.</param>
    internal static GraphSnapshot KeepChance(GraphSnapshot graph, Guid? scope = null) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node =>
        {
            var id = scope is { } owner ? DeriveId(owner, node.Id) : node.Id;
            if (ParticleRandomLowering.HasAutomaticSampleIndex(graph, node))
                return ParticleRandomLowering.WithSampleIndex(node, ParticleRandomLowering.AutomaticSampleIndex(id));
            if (node.ChildGraph is not { } child) return node;
            var parameters = node.GroupAsset is null || AloneIdOf(node) is not null ? node.Parameters
                : [.. node.Parameters ?? [], new(AloneIdParameter, "string", System.Text.Json.JsonSerializer.SerializeToElement(id))];
            return node with { ChildGraph = KeepChance(child, scope is null ? null : id), Parameters = parameters };
        })]
    };

    private static GraphSnapshot Clone(GraphSnapshot graph, Guid scope) => Clone(graph, scope, out _);

    /// <summary>Copies a graph with every node id derived from <paramref name="scope"/> (stable for the same scope).</summary>
    internal static GraphSnapshot Clone(GraphSnapshot graph, Guid scope, out IReadOnlyDictionary<Guid, Guid> map)
    {
        var ids = new Dictionary<Guid, Guid>();
        map = ids;
        void Collect(GraphSnapshot current, Guid owner)
        {
            foreach (var node in current.Nodes)
            {
                ids.Add(node.Id, DeriveId(owner, node.Id));
                if (node.ChildGraph is { } child) Collect(child, ids[node.Id]);
            }
        }
        Collect(graph, scope);
        GraphSnapshot Copy(GraphSnapshot current)
        {
            var nodes = current.Nodes.Select(node => node with
            {
                Id = ids[node.Id], Parameters = GpuParticleEditorService.RemapReferences(node, ids),
                ChildGraph = node.ChildGraph is null ? null : Copy(node.ChildGraph)
            }).ToArray();
            return current with
            {
                Nodes = nodes, ExposedItems = GroupExposedItems.Remap(current.ExposedItems, ids),
                Connections = current.Connections.Select(connection => connection with
                {
                    SourceNodeId = ids[connection.SourceNodeId], TargetNodeId = ids[connection.TargetNodeId],
                    SourcePortId = SpawnableGroupSchema.RemapPort(current.Nodes.Single(node => node.Id == connection.SourceNodeId),
                        nodes.Single(node => node.Id == ids[connection.SourceNodeId]).ChildGraph, connection.SourcePortId),
                    TargetPortId = SpawnableGroupSchema.RemapPort(current.Nodes.Single(node => node.Id == connection.TargetNodeId),
                        nodes.Single(node => node.Id == ids[connection.TargetNodeId]).ChildGraph, connection.TargetPortId)
                }).ToArray()
            };
        }
        return Copy(graph);
    }

    internal static Guid DeriveId(Guid scope, Guid source)
    {
        Span<byte> input = stackalloc byte[32];
        scope.TryWriteBytes(input[..16], bigEndian: true, out _);
        source.TryWriteBytes(input[16..], bigEndian: true, out _);
        Span<byte> hash = stackalloc byte[32];
        SHA256.HashData(input, hash);
        hash[6] = (byte)((hash[6] & 15) | 0x80);
        hash[8] = (byte)((hash[8] & 63) | 0x80);
        return new Guid(hash[..16], bigEndian: true);
    }
}
