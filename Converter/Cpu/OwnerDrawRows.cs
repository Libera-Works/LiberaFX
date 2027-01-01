using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>#283 (docs/design/time-determinism.md, "Attached effects"): the draws whose Draw Matrix is the owner's
/// matrix times a matrix that does not depend on the owner. Their Draw Matrix rows are listed in the scope's render
/// configuration ("ownerDrawRows"), and the runtime draws them at the owner's present pose between fixed steps.</summary>
internal static class OwnerDrawRows
{
    public const string Property = "ownerDrawRows";

    /// <summary>The ids of the nodes (CPU and GPU particles, Direct Draws, Ribbon renderers) whose Draw Matrix follows
    /// the owner, found by data flow in the authored graph, before Owner Matrix nodes are routed into scopes.</summary>
    public static IReadOnlySet<Guid> Targets(GraphSnapshot graph)
    {
        var targets = new HashSet<Guid>();
        Scope(RerouteLowering.Lower(graph), new HashSet<Guid>(), targets); // a reroute, named or not, is only the way of a wire
        return targets;
    }

    // dependentInputs: the scope's input nodes whose outer value depends on the owner.
    private static void Scope(GraphSnapshot graph, IReadOnlySet<Guid> dependentInputs, HashSet<Guid> targets)
    {
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        var depends = new Dictionary<Guid, bool>();

        bool Depends(Guid id)
        {
            if (depends.TryGetValue(id, out var known)) return known;
            depends[id] = true; // a cycle counts as dependent
            var result = !nodes.TryGetValue(id, out var node) || OwnerMatrixLowering.IsNode(node.Kind) ||
                dependentInputs.Contains(id) || node.ChildGraph is not null ||
                incoming[id].Any(edge => Depends(edge.SourceNodeId));
            depends[id] = result;
            return result;
        }

        // The owner's matrix times owner-independent matrices: Owner Matrix, Matrix Multiply (parent ×
        // local) and Transform (parent × its own TRS).
        bool Relative(Guid id, int depth = 0)
        {
            if (depth > 64 || !nodes.TryGetValue(id, out var node)) return false;
            if (OwnerMatrixLowering.IsNode(node.Kind)) return true;
            var inputs = incoming[id].ToArray();
            GraphConnectionSnapshot? Parent() => inputs.SingleOrDefault(edge => edge.TargetPortId == "parent");
            switch (node.Kind.Value)
            {
                case "MatrixMultiply":
                case "Transform":
                    return Parent() is { } parent && Relative(parent.SourceNodeId, depth + 1) &&
                        inputs.Where(edge => edge != parent).All(edge => !Depends(edge.SourceNodeId));
                default:
                    return false;
            }
        }

        foreach (var edge in graph.Connections.Where(edge => edge.TargetPortId == "drawMatrix"))
        {
            if (!Relative(edge.SourceNodeId)) continue;
            targets.Add(edge.TargetNodeId);
            // #648: the Ribbon cards of a Direct Draw are drawn by themselves later, with its matrix in rows under their own ids (RibbonRendererSchema.Lift).
            if (nodes.TryGetValue(edge.TargetNodeId, out var drawer) && DirectDrawSchema.IsNode(drawer.Kind) && drawer.ChildGraph is { } cards)
                targets.UnionWith(cards.Nodes.Where(card => RibbonRendererSchema.Is(card.Kind)).Select(card => card.Id));
        }

        foreach (var node in graph.Nodes)
        {
            if (node.ChildGraph is not { } child) continue;
            if (node.Kind != GraphNodeKind.GraphGroup && node.Kind != GraphNodeKind.SpawnableGroup) continue;
            // An Effect node's copy reads its own Matrix input as its owner, which need not follow this owner.
            if (EffectNodeSchema.MatrixInput(child) is not null) continue;
            var inner = new HashSet<Guid>();
            foreach (var pin in incoming[node.Id].Where(edge => Depends(edge.SourceNodeId)))
            foreach (var input in child.Nodes)
                if (pin.TargetPortId == GroupBoundarySchema.InputPortId(input.Id) || pin.TargetPortId == SpawnableGroupSchema.PortId(input.Id))
                    inner.Add(input.Id);
            Scope(child, inner, targets);
        }
    }

    /// <summary>Adds "ownerDrawRows" (each a Draw Matrix's four row node ids) to a scope's render configuration: the
    /// CPU, Direct and Ribbon draws whose rows belong to a target, the GPU draw transforms of a target, and the ribbons of GPU
    /// particles among them, whose rows are in the scope's GPU program.</summary>
    public static byte[] AddTo(byte[] renderConfiguration, IReadOnlySet<Guid> targets, GraphSnapshot scope)
    {
        if (targets.Count == 0 || renderConfiguration.Length == 0) return renderConfiguration;
        var firstRows = targets.Select(target => CpuEmitterMatrixLowering.RowIds(target, "draw")[0]).ToHashSet();
        var root = JsonNode.Parse(renderConfiguration);
        if (root is not JsonObject document) return renderConfiguration;
        var groups = new List<Guid[]>();
        void Add(JsonNode? rows)
        {
            if (rows is not JsonArray array || array.Count != 4) return;
            var ids = array.Select(row => Guid.TryParse(row?.GetValue<string>(), out var id) ? id : Guid.Empty).ToArray();
            if (ids.Any(id => id == Guid.Empty) || groups.Any(group => group.SequenceEqual(ids))) return;
            groups.Add(ids);
        }
        void Walk(JsonNode? node)
        {
            switch (node)
            {
                case JsonObject item:
                    foreach (var (key, value) in item)
                    {
                        if (key is "drawMatrixRowNodeIds" or "sourceDrawMatrixRowNodeIds" && value is JsonArray rows &&
                            rows.Count == 4 && Guid.TryParse(rows[0]?.GetValue<string>(), out var first) && firstRows.Contains(first))
                            Add(rows);
                        else Walk(value);
                    }
                    break;
                case JsonArray array:
                    foreach (var value in array) Walk(value);
                    break;
            }
        }
        Walk(document["cpuParticles"]);
        Walk(document["nodes"]);
        if (document["gpuDrawTransforms"] is JsonArray gpu)
            foreach (var entry in gpu)
                if (Guid.TryParse(entry?["nodeId"]?.GetValue<string>(), out var id) && targets.Contains(id))
                    Add(entry!["rowNodeIds"]);
        foreach (var card in GroupBoundaryLowering.Lower(scope).Nodes.Where(node => targets.Contains(node.Id) && RibbonRendererCompiler.IsGpuTopology(node)))
            groups.Add(CpuEmitterMatrixLowering.RowIds(card.Id, "draw"));
        if (groups.Count == 0) return renderConfiguration;
        document[Property] = new JsonArray(groups.Select(group =>
            (JsonNode)new JsonArray(group.Select(id => (JsonNode)JsonValue.Create(id.ToString("D"))!).ToArray())).ToArray());
        return System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(document);
    }
}
