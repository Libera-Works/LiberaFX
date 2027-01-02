using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>
/// Cuts a value of a geometry card where an attribute of the vertex itself comes in, which is a Read Point Attribute or Read Point Attributes
/// without a Location (docs/design/values-from-attributes.md). What depends on the attribute becomes a rule of the card, with its nodes as they
/// are. What does not stays where it is, is evaluated once for each draw, and enters the rule as a value from outside.
/// </summary>
internal static class GeometryValueLowering
{
    private const int FirstUv0 = 0x4000; // geometry_plan::kLbRowUv0, then UV1 and Color; before it the attributes that have a name
    private const int MaximumColumns = 32; // geometry_plan::kLbMaxRowColumns
    private const int Values = 15; // those of a modifier: Step::varies
    private const int LastCard = 8; // Transform: the modifiers after it make new points

    /// <summary>The card moves points that are there, or is a Sweep along curves that stay (validRows in GeometryPlanLayout.cpp).</summary>
    private static bool Takes(GeometryRow row) => row.Modifier is { Kind: <= LastCard } || row.Sweep is { Path: GeometrySweep.PointSetPath, Follows: false, Revolves: false };
    private static readonly string[] BuiltIn = ["UV0", "UV1", "Color"];
    private static readonly string[] Lanes = ["r", "g", "b", "a"];

    /// <summary>The effect with its rules, and the table that knows which attributes they read.</summary>
    public static (GraphSnapshot Graph, PointSetTable Table) Lower(GraphSnapshot root, PointSetTable table)
    {
        var reads = new HashSet<string>(StringComparer.Ordinal);
        var graph = Lower(root, table, reads, []);
        return reads.Count == 0 ? (root, table) : (graph, table with { HostReads = table.HostReads.Concat(reads).ToHashSet(StringComparer.Ordinal) });
    }

    private static GraphSnapshot Lower(GraphSnapshot graph, PointSetTable table, HashSet<string> reads, IReadOnlyList<Guid> path)
    {
        var found = reads.Count;
        var nodes = graph.Nodes.Select(node => node.ChildGraph is { } child && (node.Kind == GraphNodeKind.GraphGroup || node.Kind == GraphNodeKind.SpawnableGroup)
            ? node with { ChildGraph = Lower(child, table, reads, [.. path, node.Id]) } : node).ToArray();
        if (reads.Count != found) graph = graph with { Nodes = nodes };
        return graph.Nodes.Any(node => ProceduralGraph.IsModel(node.Kind)) && OfTheVertex(graph).Any()
            ? new Scope(RerouteLowering.Lower(graph), table, reads, path).Lower() : graph;
    }

    private static IEnumerable<GraphNodeSnapshot> OfTheVertex(GraphSnapshot graph) => graph.Nodes.Where(node => node.Kind.Value is "PointSetRead" or PointAttributeReadSchema.Kind &&
        !graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == "location"));

    /// <summary>One lane that a rule reads: a column of the mesh, or a value from outside.</summary>
    internal readonly record struct Lane(bool Outer, int Number, int Component);

    private sealed class Scope(GraphSnapshot graph, PointSetTable table, HashSet<string> reads, IReadOnlyList<Guid> path)
    {
        private readonly Dictionary<Guid, GraphNodeSnapshot> nodes = graph.Nodes.ToDictionary(node => node.Id);
        private readonly IReadOnlyDictionary<Guid, GraphNodeDefinition> types = GraphPolymorphism.Resolve(graph);
        private readonly ILookup<Guid, GraphConnectionSnapshot> incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
        private readonly ILookup<Guid, GraphConnectionSnapshot> outgoing = graph.Connections.ToLookup(edge => edge.SourceNodeId);
        private readonly HashSet<Guid> readers = [], varying = []; // `varying` has the readers and all that depends on them
        private readonly List<GraphNodeSnapshot> added = [];
        private readonly List<GraphConnectionSnapshot> wires = [];

        public GraphSnapshot Lower()
        {
            foreach (var reader in OfTheVertex(graph))
            {
                var after = After(reader.Id);
                // A reader that reaches no model keeps the message that it needs a Location.
                if (!after.SelectMany(id => outgoing[id]).Any(edge => IsModel(edge.TargetNodeId))) continue;
                readers.Add(reader.Id);
                varying.UnionWith(after);
            }
            if (readers.Count == 0) return graph;
            foreach (var id in varying)
                if (!After(id).SelectMany(node => outgoing[node]).Any(edge => IsModel(edge.TargetNodeId)))
                    throw Error(nodes[id], $"'{nodes[id].Name}' uses an attribute of the vertex itself, as '{nodes[readers.First(reader => After(reader).Contains(id))].Name}' has no Location. " +
                        "Only the pins of a Procedural Model can take such a value. Connect a Location, or take this node away.");
            var models = graph.Nodes.Where(node => IsModel(node.Id) && incoming[node.Id].Any(edge => varying.Contains(edge.SourceNodeId))).ToDictionary(node => node.Id, WithRules);
            return graph with
            {
                Nodes = [.. graph.Nodes.Where(node => !varying.Contains(node.Id)).Select(node => models.GetValueOrDefault(node.Id) ?? node), .. added],
                Connections = [.. graph.Connections.Where(edge => !varying.Contains(edge.SourceNodeId) && !varying.Contains(edge.TargetNodeId)), .. wires]
            };
        }

        private bool IsModel(Guid id) => ProceduralGraph.IsModel(nodes[id].Kind);

        private HashSet<Guid> After(Guid first)
        {
            var found = new HashSet<Guid> { first };
            var open = new Stack<Guid>([first]);
            while (open.TryPop(out var id))
                foreach (var edge in outgoing[id])
                    if (!IsModel(edge.TargetNodeId) && found.Add(edge.TargetNodeId)) open.Push(edge.TargetNodeId);
            return found;
        }

        private InvalidDataException Error(GraphNodeSnapshot node, string message) => NodeAvailability.NodeError(message, node.Id, path);

        private GraphNodeSnapshot WithRules(GraphNodeSnapshot model)
        {
            var rows = ProceduralGeometryGraph.Rows(ProceduralResourceSchema.ReadEffective(model));
            var outer = new List<(Guid Source, string? Port, int Component)>();
            var rules = new List<GeometryRules.Rule>();
            foreach (var card in incoming[model.Id].Where(edge => varying.Contains(edge.SourceNodeId)).GroupBy(edge =>
                ProceduralResourceSchema.TryParseScalarPort(edge.TargetPortId, out var stage, out _) ? stage : Guid.Empty))
            {
                var row = rows.FirstOrDefault(item => item.Id == card.Key);
                if (row is null) continue; // the result does not need the card
                if (!Takes(row))
                    throw Error(model, $"'{row.Name}' of '{model.Name}' cannot take a value that differs from vertex to vertex, because it makes new points or rings. " +
                        "Transform, Twist, Bend, Taper, Wave, Swirl, Noise, Round and Inflate can, and a Sweep along the curves of a Point Set from curve to curve.");
                var values = card.ToDictionary(edge =>
                {
                    ProceduralResourceSchema.TryParseScalarPort(edge.TargetPortId, out _, out var index);
                    return index;
                });
                rules.Add(new(row.Id, values.Keys.Aggregate(0u, (bits, index) => bits | 1u << index), Program(model, row, values, outer)));
            }
            if (rules.Count == 0) return model;
            var blocks = (outer.Count + 3) / 4;
            if (blocks > GeometryRules.MaximumOuterBlocks)
                throw Error(model, $"The values of '{model.Name}' that come from attributes read {outer.Count} numbers that do not; they can read {GeometryRules.MaximumOuterBlocks * 4}.");
            for (var block = 0; block < blocks; block++)
            {
                var id = Id($"outside:{model.Id:D}:{block}");
                added.Add(Node("ComposeVector4", id, $"{model.Name}: from outside", model.X - 40, model.Y));
                for (var lane = 0; lane < 4 && block * 4 + lane < outer.Count; lane++) wires.Add(Scalar(outer[block * 4 + lane], id, Lanes[lane]));
                wires.Add(new(id, model.Id, GeometryRules.OuterPort(block), "value"));
            }
            return GeometryCopyAttributes.Bind(model, table.Columns) with { Parameters = [.. model.Parameters ?? [], new GeometryRules(blocks, rules).Saved()] };
        }

        // A component of a value, as a wire of one number. The same split serves all its components.
        private GraphConnectionSnapshot Scalar((Guid Source, string? Port, int Component) from, Guid target, string port)
        {
            var type = TypeOf(from.Source, from.Port);
            if (type == "Float") return new(from.Source, target, port, from.Port);
            var split = Id($"split:{from.Source:D}:{from.Port}");
            if (added.All(node => node.Id != split))
            {
                var source = nodes[from.Source];
                var wire = new GraphConnectionSnapshot(from.Source, split, "a", from.Port);
                if (type == "Color")
                {
                    var four = Id($"four:{from.Source:D}:{from.Port}");
                    added.Add(Node("ColorToVector4", four, source.Name, source.X, source.Y));
                    wires.Add(wire with { TargetNodeId = four });
                    wire = new(four, split, "a");
                }
                added.Add(Node("BreakVector" + RenderGraphContract.Width(type!), split, source.Name, source.X, source.Y));
                wires.Add(wire);
            }
            return new(split, target, port, "xyzw"[from.Component].ToString());
        }

        private string? TypeOf(Guid id, string? port) => types[id].GetOutputPortType(port);

        // The nodes between the attributes and the pins of one card, as the graph of a Point Attributes card.
        private byte[] Program(GraphNodeSnapshot model, GeometryRow row, Dictionary<int, GraphConnectionSnapshot> values, List<(Guid Source, string? Port, int Component)> outer)
        {
            var (inside, edges, lanes) = (new List<GraphNodeSnapshot>(), new List<GraphConnectionSnapshot>(), new List<Lane>());
            var given = new Dictionary<(Guid, string?), Guid>();
            var open = new Stack<Guid>();
            var taken = new HashSet<Guid>();

            Guid Slot(Lane lane)
            {
                var index = lanes.IndexOf(lane);
                if (index < 0)
                {
                    index = lanes.Count;
                    lanes.Add(lane);
                    inside.Add(Node(RenderGraphSchema.ParticleCustomKind, Id($"slot:{row.Id:D}:{index}"), $"Input {index}", 0, 0,
                        new NodeParameterSnapshot("slot", "int", JsonSerializer.SerializeToElement(index))));
                }
                return Id($"slot:{row.Id:D}:{index}");
            }
            // The value of an output that is not calculated here, from its lanes, with the type it has.
            Guid Given(Guid source, string? port, string type)
            {
                if (given.TryGetValue((source, port), out var known)) return known;
                var width = RenderGraphContract.Width(type);
                var column = readers.Contains(source) ? Column(nodes[source], port, row) : -1;
                Guid Part(int component)
                {
                    if (column >= 0) return Slot(new(false, column, component));
                    var number = outer.IndexOf((source, port, component));
                    if (number < 0)
                    {
                        number = outer.Count;
                        outer.Add((source, port, component));
                    }
                    return Slot(new(true, number / 4, number % 4));
                }
                if (width == 1) return given[(source, port)] = Part(0);
                var id = Id($"value:{row.Id:D}:{source:D}:{port}");
                inside.Add(Node("ComposeVector" + width, id, nodes[source].Name, 0, 0));
                for (var component = 0; component < width; component++) edges.Add(new(Part(component), id, width == 4 ? Lanes[component] : "xyz"[component].ToString()));
                if (type == "Color")
                {
                    var color = Id($"color:{row.Id:D}:{source:D}:{port}");
                    inside.Add(Node("Vector4ToColor", color, nodes[source].Name, 0, 0));
                    edges.Add(new(id, color, "a", "value"));
                    id = color;
                }
                return given[(source, port)] = id;
            }
            void Take(GraphConnectionSnapshot edge)
            {
                var type = TypeOf(edge.SourceNodeId, edge.SourcePortId);
                // A truth value or a whole number cannot come from outside: its node is calculated here too.
                if (readers.Contains(edge.SourceNodeId) || !varying.Contains(edge.SourceNodeId) && type is "Float" or "FloatX2" or "FloatX3" or "FloatX4" or "Color")
                {
                    var id = Given(edge.SourceNodeId, edge.SourcePortId, type!);
                    edges.Add(edge with { SourceNodeId = id, SourcePortId = GraphNodeDefinition.Find(inside.First(node => node.Id == id).Kind)!.OutputPorts is [var only, ..] ? only.Id : null });
                    return;
                }
                edges.Add(edge);
                if (taken.Add(edge.SourceNodeId)) open.Push(edge.SourceNodeId);
            }

            var output = Id($"output:{row.Id:D}");
            foreach (var (index, edge) in values) Take(edge with { TargetNodeId = output, TargetPortId = PointAttributeColumns.PinPrefix + Name(index) });
            while (open.TryPop(out var id))
            {
                inside.Add(nodes[id]);
                foreach (var edge in incoming[id]) Take(edge);
            }
            var own = inside.Where(node => taken.Contains(node.Id)).ToArray();
            if (NodeAvailability.Problems(new(own, []), NodePlace.PointAttributes, path).FirstOrDefault() is { } problem)
                throw NodeAvailability.NodeError($"A value of '{row.Name}' comes from an attribute, so it is calculated as in the graph of Point Attributes. {NodeAvailability.Describe(problem)}", problem.Node.Id, problem.Path);
            var owner = GraphNodeDefinition.Find(new GraphNodeKind(PointAttributeCompilation.OwnerKind))!;
            inside.Add(Node(RenderGraphSchema.OutputKind, output, row.Name, 0, 0,
                new NodeParameterSnapshot(RenderGraphSchema.RendererTypeParameter, "string", JsonSerializer.SerializeToElement(owner.TypeId.ToString("D"))),
                new NodeParameterSnapshot(PointAttributeColumns.Parameter, "string", JsonSerializer.SerializeToElement(string.Join(", ", values.Keys.Order().Select(index => Name(index) + ":Float"))))));
            if (lanes.Where(lane => !lane.Outer).Select(lane => lane.Number).Distinct().Count() is > MaximumColumns and var read)
                throw Error(model, $"The values of '{row.Name}' read {read} attributes; the values of one card can read {MaximumColumns}.");
            return PointAttributeCompilation.CompileRows(Node(PointAttributeCompilation.OwnerKind, row.Id, row.Name, 0, 0) with { ChildGraph = new(inside, edges) }, lanes,
                [.. Enumerable.Range(0, Values).Select(index => new PointAttributeColumns.Column(Name(index), 1))]);
        }

        private static string Name(int value) => "V" + value;

        private int Column(GraphNodeSnapshot reader, string? port, GeometryRow row)
        {
            if (PointAttributeReadSchema.IsNode(reader.Kind))
            {
                reads.Add(PointAttributeReadSchema.Name(reader.Parameters));
                return CpuParticleCompilation.AttributeOf(reader, table) - PointAttributeColumns.FirstColumn;
            }
            if (row.Sweep is not null)
                throw Error(reader, $"'{reader.Name}' has no Location, so '{row.Name}' asks it for a value of each curve, and a curve has only named attributes. Use Read Point Attribute.");
            var index = Array.IndexOf(BuiltIn, port);
            if (index < 0)
                throw Error(reader, $"'{reader.Name}' has no Location, so it reads the vertex itself, and there it has UV0, UV1 and Color. '{port}' can be changed by the cards before.");
            reads.Add(port!);
            return FirstUv0 + index;
        }

        private static GraphNodeSnapshot Node(string kind, Guid id, string name, double x, double y, params NodeParameterSnapshot[] parameters)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
            return new(id, definition.Kind, name, x, y, definition.PortType, definition.PortCategory, Parameters: parameters.Length == 0 ? null : parameters);
        }

        private static Guid Id(string seed) => new(SHA256.HashData(Encoding.UTF8.GetBytes("LiberaFx.geometry.value:" + seed)).AsSpan(0, 16), true);
    }
}
