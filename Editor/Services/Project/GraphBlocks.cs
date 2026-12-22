using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Project;

/// <summary>
/// The blocks of a sample graph or a standard module (#358), as a person divides a large graph: each block has a comment frame
/// with a title, and a value that another block uses goes there by name (a Named Reroute), not by a long wire. A node that only
/// reads the particle or the emitter is repeated in each block that uses it.
/// </summary>
/// <param name="ids">For a module made in code: the ids of the added nodes, from their names, so that it is the same each time. Its readers
/// are not repeated, because a saved copy is matched by its nodes (<see cref="GraphSnapshot.SameModule"/>).</param>
internal sealed class GraphBlocks(Func<string, Guid>? ids = null)
{
    private Guid NewId(string name) => ids?.Invoke(name) ?? Guid.NewGuid();
    private readonly List<(string Title, string Text)> _blocks = [];
    private readonly Dictionary<string, byte[]> _pictures = [];
    private readonly Dictionary<Guid, string> _block = [];
    private string? _current;

    public void Begin(string title, string text)
    {
        if (_blocks.All(block => block.Title != title)) _blocks.Add((title, text));
        _current = title;
    }

    public void Picture(byte[] png) => _pictures[_current!] = png;

    public void Take(Guid node) { if (_current is { } title) _block[node] = title; }

    public GraphSnapshot Build(IReadOnlyList<GraphNodeSnapshot> all, IReadOnlyList<GraphConnectionSnapshot> wires)
    {
        if (_blocks.Count == 0) return new(SnapshotLayout.Arrange(all, wires), wires.ToArray());
        // The nodes from before the first block, such as the output of the stage, end in the last one.
        string Of(Guid id) => _block.GetValueOrDefault(id, _blocks[^1].Title);
        var nodes = all.ToList();
        var block = all.ToDictionary(node => node.Id, node => Of(node.Id));
        var byId = all.ToDictionary(node => node.Id);
        var edges = new List<GraphConnectionSnapshot>();
        var names = new Dictionary<(Guid, string?), string>();
        var copies = new Dictionary<(Guid, string?, string), Guid>();
        foreach (var wire in wires)
        {
            var source = byId[wire.SourceNodeId];
            var target = block[wire.TargetNodeId];
            if (block[source.Id] == target) { edges.Add(wire); continue; }
            var repeat = ids is null && (source.Kind.Value is "CpuParticleAttributesInput" or "CpuParticleEmitterInput" or "CpuParticleId" ||
                GraphNodeDefinition.Find(source.Kind)?.TypeName is "CpuParticleAttributesInput" or "CpuParticleEmitterInput" or "CpuParticleId");
            var key = (source.Id, repeat ? null : wire.SourcePortId, target);
            if (!copies.TryGetValue(key, out var copy))
            {
                copies[key] = copy = NewId($"{source.Name}.{wire.SourcePortId} in {target}");
                if (repeat) nodes.Add(source with { Id = copy });
                else
                {
                    if (!names.TryGetValue((source.Id, wire.SourcePortId), out var name))
                    {
                        name = names.ContainsValue(source.Name) ? $"{source.Name} ({wire.SourcePortId})" : source.Name;
                        if (names.ContainsValue(name)) throw new InvalidOperationException($"Two values of the blocks are called {name}.");
                        names[(source.Id, wire.SourcePortId)] = name;
                        var declaration = Named("NamedRerouteDeclaration", NewId("name " + name), name);
                        nodes.Add(declaration);
                        block[declaration.Id] = block[source.Id];
                        edges.Add(new(source.Id, declaration.Id, "in", wire.SourcePortId));
                    }
                    nodes.Add(Named("NamedRerouteUsage", copy, name));
                }
                block[copy] = target;
            }
            edges.Add(repeat ? wire with { SourceNodeId = copy } : new GraphConnectionSnapshot(copy, wire.TargetNodeId, wire.TargetPortId, "out"));
        }
        // A repeated reader that its own block does not use.
        var idle = copies.Keys.Where(key => key.Item2 is null && nodes.Any(node => node.Id == copies[key] && node.Kind == byId[key.Item1].Kind))
            .Select(key => key.Item1).Where(id => edges.All(edge => edge.SourceNodeId != id && edge.TargetNodeId != id)).ToHashSet();
        nodes.RemoveAll(node => idle.Contains(node.Id));

        var frames = new Dictionary<Guid, Guid>();
        var comment = GraphNodeDefinition.Find(GraphNodeKind.Comment)!;
        foreach (var (title, text) in _blocks)
        {
            var frame = new GraphNodeSnapshot(NewId("block " + title), comment.Kind, title, 0, 0, comment.PortType, comment.PortCategory,
                Parameters: [new("text", "string", JsonSerializer.SerializeToElement(text)),
                    .. _pictures.TryGetValue(title, out var png) ? new NodeParameterSnapshot[] { new("image", "commentImage", JsonSerializer.SerializeToElement(Convert.ToBase64String(png))) } : []]);
            foreach (var node in nodes.Where(node => node.Kind != GraphNodeKind.Comment && block[node.Id] == title)) frames[node.Id] = frame.Id;
            nodes.Add(frame);
        }
        return new(SnapshotLayout.Arrange(nodes, edges, frames), edges.ToArray());
    }

    private static GraphNodeSnapshot Named(string type, Guid id, string name)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.TypeName == type && item.Namespace == "LiberaFx");
        return new(id, definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new("name", "string", JsonSerializer.SerializeToElement(name))]);
    }
}
