using LiberaFx.Converter.Cpu;
using Source = LiberaFx.Converter.Cpu.CameraLoweringBuilder.Source;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #396 (docs/design/effect-node.md, "The place of a placed effect"): a placed effect plays as if it were played alone. Alone,
/// its positions count from its origin O, where its owner is at the start. In an Effect node they would count from the origin of
/// the effect around it, so a birth position by a formula or a shape would stay there. This pass gives every Effect node a
/// place D: where its Matrix is at the start (the world origin for an effect that never reads its owner). Inside, everything
/// counts from D:
/// <list type="bullet">
/// <item>What comes in and is in the world (the Matrix, the world identity, cameras, World Positions) loses D.</item>
/// <item>What places something (Draw Matrices, the Matrix of an Effect node or an Instance Matrix inside) and World Positions
/// that go out get D back. So the runtime and the engines need to know nothing: a wire between two graphs, a Draw Matrix and an
/// Instance Matrix count from O of the effect the game plays, as before.</item>
/// </list>
/// Points that the game hands over (External Points of a slot, Shared Points) are places in the game's world, so no node may
/// move them. They count from O; so an effect that reads them has no D and counts from O as a whole, also in a placed effect.
/// A value that goes straight from an input to a placement is left as it is. What leaves a Spawnable Group can only be stored or
/// handed to the next group, so it is moved inside the group it comes from: by an output beside the one it had. Runs after <see cref="OwnerMatrixLowering"/> has
/// routed the owner's matrix, and before Spawn Input (Matrix) is split into rows. Effects without an Effect node are not touched.
/// </summary>
internal static class EffectPlaceLowering
{
    /// <summary>On a Spawn Input or Output of an Effect node's copy: its value is in the world.</summary>
    private const string WorldParameter = "gameIoWorld";
    /// <summary>A hidden input of a Direct Draw: the Draw Matrix of its Ribbon cards that draw a ◆ topology
    /// (<see cref="RibbonRendererSchema.Lift"/>), whose points are not placed by the world identity.</summary>
    public const string TopologyMatrixPort = "topologyMatrix";

    private enum World { None = 0, Place = 1, Delta = 2 }

    /// <summary>The mark of a value in the world: a position, or a matrix that places something.</summary>
    public static NodeParameterSnapshot WorldMark { get; } = Mark(World.Place);

    private static NodeParameterSnapshot Mark(World kind) => new(WorldParameter, "int", System.Text.Json.JsonSerializer.SerializeToElement((int)kind));

    /// <summary>The mark for a pin that stands for <paramref name="port"/> of a Game I/O card; null when it is not in the world.</summary>
    public static NodeParameterSnapshot? MarkOf(GraphNodeSnapshot card, string port)
    {
        if (card.Kind.Value == "CurrentCamera") return port == "matrix" ? WorldMark : null;
        if (InnerGameIoLowering.IsDiscontinuity(card.Kind))
            return port is "previous" or "next" ? WorldMark : port == "delta" ? Mark(World.Delta) : null;
        if (port == InnerGameIoLowering.PositionPort) return WorldMark;
        return port == "value" && GameIoSchema.HoldsWorldPosition(card) ? WorldMark : null;
    }

    private static World Marked(GraphNodeSnapshot node) =>
        node.Parameters?.FirstOrDefault(item => item.Id == WorldParameter)?.Value is { } value ? (World)value.GetInt32() : World.None;

    /// <summary>The Effect nodes whose effect reads its owner: what <see cref="Lower"/> needs from the graph before Owner Matrix
    /// is routed. Null when there is no Effect node or the graph was lowered before.</summary>
    public static HashSet<Guid>? ReadOwners(GraphSnapshot graph)
    {
        HashSet<Guid>? readers = null;
        void Visit(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                if (node.ChildGraph is not { } child) continue;
                if (EffectNodeSchema.IsEffect(node) && EffectNodeSchema.MatrixInput(child) is not null)
                {
                    readers ??= [];
                    if (OwnerMatrixLowering.ReadsOwner(child)) readers.Add(node.Id);
                }
                Visit(child);
            }
        }
        Visit(graph);
        return readers;
    }

    /// <param name="readers"><see cref="ReadOwners"/> of the graph before Owner Matrix was routed.</param>
    /// <param name="hasOrigin">Whether the effect the game plays has an origin other than the world's.</param>
    /// <param name="routes">Values that leave Spawnable Groups; a World Position is written beside the output it leaves by.</param>
    public static GraphSnapshot Lower(GraphSnapshot graph, IReadOnlySet<Guid> readers, bool hasOrigin, ref IReadOnlyList<SpawnableValueRoute> routes)
    {
        var context = new Context(readers, hasOrigin, routes.Select(route => new Written(route, [])).ToList());
        var result = new Scope(context, graph, null, null).Lower();
        routes = context.Routes.Select(item => context.Written.TryGetValue(item.Route.TargetNodeId, out var target) ? item.Route with { TargetNodeId = target } : item.Route).ToArray();
        return result;
    }

    /// <summary>The place of a placed effect, added or taken away.</summary>
    private readonly record struct Shift(Scope Effect, bool Inward);

    /// <summary>A route, and what the group has to add to the value it writes.</summary>
    private sealed record Written(SpawnableValueRoute Route, Shift[] Shifts);

    private sealed record Context(IReadOnlySet<Guid> Readers, bool HasOrigin, List<Written> Routes)
    {
        /// <summary>An output that a route wrote, and the value the route writes now.</summary>
        public Dictionary<Guid, Guid> Written { get; } = [];
    }

    private sealed class Scope
    {
        private static readonly GraphNodeSnapshot Root = new(Guid.Empty, GraphNodeKind.GraphGroup, "Effect", 0, 0, "", default);
        private readonly Context _context;
        private readonly GraphSnapshot _graph;
        private readonly GraphNodeSnapshot? _owner; // the group this graph is in; null: the effect the game plays
        private readonly Scope? _parent;
        private readonly bool _isEffect;
        private readonly bool _hasPlace; // an Effect node with a D of its own
        private readonly Scope? _placed; // the placed effect that positions count from; null: they count from O
        private readonly List<GraphNodeSnapshot> _nodes;
        private readonly List<GraphConnectionSnapshot> _edges;
        private readonly CameraLoweringBuilder _build;
        private readonly Dictionary<Guid, World> _incoming = []; // inputs whose value counts from O, not from D
        private readonly Dictionary<Guid, Scope> _children = [];
        private readonly Dictionary<Guid, (GraphNodeSnapshot Output, Shift[] Shifts)> _moved = []; // outputs beside those they were made from

        public Scope(Context context, GraphSnapshot graph, GraphNodeSnapshot? owner, Scope? parent)
        {
            (_context, _graph, _owner, _parent) = (context, graph, owner, parent);
            (_nodes, _edges) = (graph.Nodes.ToList(), graph.Connections.ToList());
            _build = new("EffectPlace", owner ?? Root, _nodes, _edges);
            _isEffect = owner is not null && EffectNodeSchema.IsEffect(owner) && EffectNodeSchema.MatrixInput(graph) is not null;
            _hasPlace = _isEffect && !PointSetTable.ReadsGivenPoints(graph);
            _placed = !_hasPlace ? _isEffect ? null : parent?._placed : context.HasOrigin || context.Readers.Contains(owner!.Id) ? this : null;
        }

        private bool IsSpawnable => _owner!.Kind == GraphNodeKind.SpawnableGroup;

        public GraphSnapshot Lower()
        {
            MoveRoutes();
            if (_placed is not null) Rewrite();
            else foreach (var output in _moved.Keys.ToArray()) MoveInto(_nodes.Single(node => node.Id == output));
            // A child asks this scope for D or its Matrix, which may add nodes here.
            foreach (var node in _nodes.ToArray())
                if (InnerGameIoLowering.IsPlace(node.Kind) && node.ChildGraph is not null)
                {
                    var lowered = node with { ChildGraph = Child(node).Lower() };
                    _nodes[_nodes.FindIndex(item => item.Id == node.Id)] = lowered;
                }
            return _graph with { Nodes = _nodes.ToArray(), Connections = _edges.ToArray() };
        }

        private Scope Child(GraphNodeSnapshot node) =>
            _children.TryGetValue(node.Id, out var child) ? child : _children[node.Id] = new(_context, node.ChildGraph!, node, this);

        private void Rewrite()
        {
            var authored = _nodes.ToArray();
            foreach (var node in authored)
            {
                var kind = Incoming(node);
                if (kind != World.None) _incoming[node.Id] = kind;
            }
            for (var index = 0; index < _edges.Count; index++)
            {
                var edge = _edges[index];
                if (authored.FirstOrDefault(node => node.Id == edge.TargetNodeId) is not { } target) continue; // of this pass
                var to = Outgoing(target, edge.TargetPortId);
                var from = Coming(edge);
                if (from == to) continue;
                if (LeavesSpawnable(edge))
                {
                    _edges[index] = MoveInside(edge, [new(_placed!, from == World.Place)]);
                    continue;
                }
                var source = new Source(edge.SourceNodeId, edge.SourcePortId);
                if (from != World.None) source = Move(source, from, inward: true);
                if (to != World.None) source = Move(source, to, inward: false, type: TakenType(target, edge.TargetPortId));
                _edges[index] = edge with { SourceNodeId = source.Node, SourcePortId = source.Port };
            }
            foreach (var node in authored)
                if (_moved.ContainsKey(node.Id)) MoveInto(node);
                else PlaceUnconnected(node);
        }

        // ---- Values out of Spawnable Groups ----

        private bool LeavesSpawnable(GraphConnectionSnapshot edge)
        {
            if (_children.TryGetValue(edge.SourceNodeId, out var group) && group._moved.FirstOrDefault(item => SpawnableGroupSchema.OutputPortId(item.Key) == edge.SourcePortId).Value.Output is { } output)
                edge = edge with { SourcePortId = SpawnableGroupSchema.OutputPortId(output.Id) };
            return InnerGameIoLowering.ComesFromSpawnable(_graph, edge);
        }

        // The wire from an output of the group at its start whose value is moved in there.
        private GraphConnectionSnapshot MoveInside(GraphConnectionSnapshot edge, Shift[] shifts)
        {
            var group = Child(_graph.Nodes.Single(node => node.Id == edge.SourceNodeId));
            var output = group._nodes.Single(node => SpawnableGroupSchema.OutputPortId(node.Id) == edge.SourcePortId); // a Graph Group names its pins alike
            return edge with { SourcePortId = SpawnableGroupSchema.OutputPortId(group.Moved(output, shifts)) };
        }

        // An output beside this one with a value that is moved. Its wires and routes are those of this one.
        private Guid Moved(GraphNodeSnapshot output, Shift[] shifts)
        {
            if (_moved.TryGetValue(output.Id, out var before))
            {
                (output, shifts) = (before.Output, Sum([.. before.Shifts, .. shifts]));
                if (shifts.Length == 0) return output.Id;
            }
            var id = _build.Id($"moved:{output.Id:N}:" + string.Join(":", shifts.Select(shift => $"{(shift.Inward ? "in" : "out")}:{shift.Effect._owner!.Id:N}")));
            if (!_moved.TryAdd(id, (output, shifts))) return id;
            _nodes.Add(output with { Id = id });
            _edges.AddRange(_edges.Where(edge => edge.TargetNodeId == output.Id).Select(edge => edge with { TargetNodeId = id }).ToArray());
            // A route writes what counts from D also into an output that counts from O (PlaceUnconnected).
            Shift[] added = _placed is not null && Marked(output) == World.Place && _isEffect ? [new(_placed, false), .. shifts] : shifts;
            foreach (var item in _context.Routes.ToArray())
                if (RowOf(output, item.Route.TargetNodeId) is { } row)
                    _context.Routes.Add(new(item.Route with { TargetNodeId = RowId(output, id, row) }, Sum([.. item.Shifts, .. added])));
            return id;
        }

        // What this group writes into the graphs around it. The outputs that nothing reads any more go.
        private void MoveRoutes()
        {
            if (_owner is null) return;
            for (var index = 0; index < _context.Routes.Count; index++)
            {
                var (route, shifts) = _context.Routes[index];
                if (route.SourceContainerId != _owner.Id) continue;
                var output = _nodes.Single(node => RowOf(node, route.SourceNodeId) is not null);
                if (_isEffect && Marked(output) == World.Place && _parent!._placed is { } around) shifts = Sum([.. shifts, new(around, true)]);
                if (shifts.Length == 0) continue;
                _context.Routes[index] = new(route with { SourceNodeId = RowId(output, Moved(output, shifts), RowOf(output, route.SourceNodeId)!.Value) }, []);
            }
            foreach (var output in _moved.Values.Select(item => item.Output).DistinctBy(node => node.Id).ToArray())
            {
                if (_parent!._edges.Any(edge => edge.SourceNodeId == _owner.Id && edge.SourcePortId == SpawnableGroupSchema.OutputPortId(output.Id)) ||
                    _context.Routes.Any(item => RowOf(output, item.Route.SourceNodeId) is not null)) continue;
                _nodes.RemoveAll(node => node.Id == output.Id);
                _edges.RemoveAll(edge => edge.TargetNodeId == output.Id);
                _context.Routes.RemoveAll(item => RowOf(output, item.Route.TargetNodeId) is not null);
            }
        }

        // The value of an output that MoveInside or MoveRoutes made.
        private void MoveInto(GraphNodeSnapshot output)
        {
            var shifts = _moved[output.Id].Shifts;
            var port = GraphNodeDefinition.Find(output.Kind)!.InputPorts![0].Id;
            var index = _edges.FindIndex(edge => edge.TargetNodeId == output.Id);
            if (index >= 0 && LeavesSpawnable(_edges[index]))
            {
                _edges[index] = MoveInside(_edges[index], shifts);
                return;
            }
            Source source;
            if (index >= 0) source = new(_edges[index].SourceNodeId, _edges[index].SourcePortId);
            else if (_context.Routes.Any(item => RowOf(output, item.Route.TargetNodeId) is not null)) return; // the group moves it
            else source = output.PortType != "FloatX3" ? _build.Op("Transform", "origin") : _isEffect && Marked(output) == World.Place && _placed is not null ? Place() : _build.Vector3("zero", [0, 0, 0]);
            foreach (var shift in shifts) source = Move(source, World.Place, shift.Inward, shift.Effect, output.PortType);
            if (index >= 0) _edges.RemoveAt(index);
            _build.Wire(source, output.Id, port);
        }

        // Which row of a matrix (0 for another value) a route's end is; null when it is another output.
        private static int? RowOf(GraphNodeSnapshot output, Guid end) => output.Id == end ? 0 : output.PortType != "Matrix" ? null
            : Enumerable.Range(0, 4).Where(row => SpawnInputMatrixLowering.OutputRowId(output.Id, row) == end).Select(row => (int?)row).FirstOrDefault();

        private static Guid RowId(GraphNodeSnapshot output, Guid id, int row) => output.PortType == "Matrix" ? SpawnInputMatrixLowering.OutputRowId(id, row) : id;

        // There and back is nothing.
        private static Shift[] Sum(Shift[] shifts)
        {
            var left = new List<Shift>();
            foreach (var shift in shifts)
                if (!left.Remove(shift with { Inward = !shift.Inward })) left.Add(shift);
            return [.. left];
        }

        // The world identity, or the output of a placed effect that is in the world.
        private World Coming(GraphConnectionSnapshot edge) => _incoming.TryGetValue(edge.SourceNodeId, out var kind) ? kind
            : _graph.Nodes.FirstOrDefault(node => node.Id == edge.SourceNodeId) is { } source && EffectNodeSchema.IsEffect(source) &&
              source.ChildGraph!.Nodes.FirstOrDefault(node => SpawnableGroupSchema.IsOutput(node.Kind) && SpawnableGroupSchema.OutputPortId(node.Id) == edge.SourcePortId) is { } output
                ? Marked(output) : World.None;

        // ---- Values in this graph ----

        // The world identity and the matrices of the owner and the instance go through a group unchanged.
        private World Incoming(GraphNodeSnapshot node)
        {
            if (WorldOriginLowering.IsProvider(node) || IsMatrixInput(_owner!, node)) return World.Place;
            // #424: a place without a wire starts from this effect, like the Initial value of the effect that is played.
            if (_isEffect && SpawnableGroupSchema.IsInput(node.Kind))
                return node.PortType == "FloatX3" && !_parent!._edges.Any(edge => edge.TargetNodeId == _owner!.Id && edge.TargetPortId == SpawnableGroupSchema.PortId(node.Id))
                    ? World.None : Marked(node);
            return node.Kind.Value == "InstanceInputProperty" && GameIoSchema.HoldsWorldPosition(node) ? World.Place : World.None;
        }

        private static bool IsMatrixInput(GraphNodeSnapshot group, GraphNodeSnapshot input) =>
            EffectNodeSchema.IsOwnerInput(input) || input.Id == OwnerMatrixLowering.InputId(group.Id) || input.Id == InstanceMatrixLowering.InputOf(group);

        // What a port takes: a value that counts from O, or one of this effect (None).
        private World Outgoing(GraphNodeSnapshot node, string? port)
        {
            switch (node.Kind.Value)
            {
                case "CpuParticle" or "GpuParticle" or "DirectDraw" or "Fluid2D" or "Fluid3D":
                    return port == "drawMatrix" ? World.Place : World.None;
                case var kind when PreviewDebugDraw.IsDebugNode(new(kind)):
                    return port == "matrix" ? World.Place : World.None;
                case "InstanceOutputProperty":
                    return port == "value" && GameIoSchema.HoldsWorldPosition(node) ? World.Place : World.None;
            }
            if (_isEffect && SpawnableGroupSchema.IsOutput(node.Kind)) return Marked(node);
            if (!InnerGameIoLowering.IsPlace(node.Kind) || node.ChildGraph is not { } child) return World.None;
            var spawnable = node.Kind == GraphNodeKind.SpawnableGroup;
            var input = child.Nodes.FirstOrDefault(item => spawnable
                ? SpawnableGroupSchema.IsInput(item.Kind) && SpawnableGroupSchema.PortId(item.Id) == port
                : GroupBoundarySchema.InputPortId(item.Id) == port);
            if (input is null) return World.None;
            if (WorldOriginLowering.IsProvider(input) || IsMatrixInput(node, input)) return World.Place;
            return EffectNodeSchema.IsEffect(node) ? Marked(input) : World.None;
        }

        private void PlaceUnconnected(GraphNodeSnapshot node)
        {
            GraphConnectionSnapshot? Wire(string port) => _edges.FirstOrDefault(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port);
            switch (node.Kind.Value)
            {
                // The Emitter Matrix alone: the simulation space is this effect's.
                case "CpuParticle" or "GpuParticle" when Wire("drawMatrix") is null:
                    _build.Wire(Matrix(inward: false), node.Id, "drawMatrix");
                    break;
                case var kind when PreviewDebugDraw.IsDebugNode(new(kind)) && Wire("matrix") is null:
                    _build.Wire(Matrix(inward: false), node.Id, "matrix");
                    break;
                case "DirectDraw" when node.ChildGraph is { } cards && cards.Nodes.Any(card => RibbonRendererSchema.Is(card.Kind) && TopologyLayer.Text(card, TopologyLayer.DrawParameter).Length > 0) &&
                    (Wire("drawMatrix") is not { } wire || _nodes.Any(source => source.Id == wire.SourceNodeId && WorldOriginLowering.IsProvider(source))):
                    _build.Wire(Matrix(inward: false), node.Id, TopologyMatrixPort);
                    break;
                default:
                    if (_isEffect && SpawnableGroupSchema.IsOutput(node.Kind) && Marked(node) == World.Place && node.PortType == "FloatX3" && Wire("a") is null)
                    {
                        // A group's value is written beside the output; one without any wire is this effect's origin.
                        var value = Place();
                        if (_context.Routes.Any(item => item.Route.TargetNodeId == node.Id))
                        {
                            var written = _build.Node("FloatX3", $"written:{node.Id:N}");
                            _context.Written[node.Id] = written;
                            value = Move(new(written, null), World.Place, inward: false);
                        }
                        _build.Wire(value, node.Id, "a");
                    }
                    break;
            }
        }

        // What a port that takes a place takes: a position or a matrix. The node before it may take the type of its inputs, like Add.
        private static string TakenType(GraphNodeSnapshot node, string? port)
        {
            if (node.Kind.Value == "InstanceOutputProperty") return "FloatX3";
            if (SpawnableGroupSchema.IsOutput(node.Kind)) return node.PortType;
            return node.ChildGraph?.Nodes.FirstOrDefault(item => SpawnableGroupSchema.IsInput(item.Kind) && SpawnableGroupSchema.PortId(item.Id) == port || GroupBoundarySchema.InputPortId(item.Id) == port)?.PortType ?? "Matrix";
        }

        // The value counted from D (inward) or from O; D of this effect or of one around it. A type that is not given is that of the output.
        private Source Move(Source source, World kind, bool inward, Scope? effect = null, string? type = null)
        {
            var node = _nodes.Single(item => item.Id == source.Node);
            var role = $"{(inward ? "in" : "out")}:{source.Node:N}:{source.Port}{Of(effect)}";
            if (kind == World.Place && (type ?? PortType(node, source.Port)) == "FloatX3")
                return _build.Op(inward ? "SubtractVector3" : "AddVector3", role, ("a", source), ("b", Place(effect)));
            var full = node.Parameters?.Any(item => item.Id == SpawnInputMatrixLowering.FullMark.Id) == true;
            var moved = _build.Op("MatrixMultiply", role, ("parent", Matrix(inward, full, effect)), ("local", source));
            return kind == World.Place ? moved : _build.Op("MatrixMultiply", role + ":delta", ("parent", moved), ("local", Matrix(!inward, full)));
        }

        private static string? PortType(GraphNodeSnapshot node, string? port)
        {
            if (node.ChildGraph is { } child && (child.Nodes.FirstOrDefault(item => SpawnableGroupSchema.OutputPortId(item.Id) == port) ??
                CpuParticleSchema.Boundaries(child).FirstOrDefault(item => CpuParticleSchema.PortId(item.Id) == port)) is { } output) return output.PortType;
            return GraphNodeDefinition.Find(node.Kind)?.OutputPorts?.FirstOrDefault(item => item.Id == port)?.PortType ?? node.PortType;
        }

        // A translation by D (or -D).
        private Source Matrix(bool inward, bool full = false, Scope? effect = null)
        {
            if (full) return _build.Op("ToMatrix4x4", (inward ? "in4x4" : "out4x4") + Of(effect), ("matrix", Matrix(inward, effect: effect)));
            return _build.Op("Transform", (inward ? "in" : "out") + Of(effect), ("position", !inward ? Place(effect)
                : _build.Op("SubtractVector3", "negative" + Of(effect), ("a", _build.Vector3("zero", [0, 0, 0])), ("b", Place(effect)))));
        }

        private string Of(Scope? effect) => effect is null || effect == _placed ? "" : $":{effect._owner!.Id:N}";

        /// <summary>D of the effect this graph belongs to, or of one around it, as a value in this graph.</summary>
        private Source Place(Scope? effect = null) => effect is not null && effect != _placed ? Input("place" + Of(effect), () => _parent!.Place(effect)) : !_hasPlace ? Input("place", () => _parent!.Place())
            : _context.Readers.Contains(_owner!.Id) ? Input("place", () => _parent!.PositionOfPin(_owner)) : WorldPlace();

        /// <summary>The world origin, counted from O.</summary>
        private Source WorldPlace() => _parent is null
            ? Position("world", WorldOriginLowering.Provide(_nodes, _edges)) : Input("world-place", _parent.WorldPlace);

        private Source PositionOfPin(GraphNodeSnapshot effect)
        {
            var pin = SpawnableGroupSchema.PortId(EffectNodeSchema.MatrixInput(effect.ChildGraph)!.Id);
            var wire = _edges.Single(edge => edge.TargetNodeId == effect.Id && edge.TargetPortId == pin); // OwnerMatrixLowering wires it
            return Position($"pin:{effect.Id:N}", new(wire.SourceNodeId, wire.SourcePortId));
        }

        // The point (0, 0, 0): also right for a matrix with a scale of 0.
        private Source Position(string role, Source matrix) => _build.Op("TransformPoint", "position:" + role, ("matrix", matrix));

        // A captured input: the place does not move with the owner.
        private Source Input(string role, Func<Source> outside)
        {
            var id = _build.Id(role);
            if (_nodes.Any(node => node.Id == id)) return new(id, null);
            var value = outside();
            _build.Named(IsSpawnable ? "SpawnInputVector3" : "GroupInputVector3", role, "Effect Place");
            if (IsSpawnable)
            {
                // A Spawn Input binds a value node.
                var pass = _parent!._build.Node("FloatX3", $"pass:{role}:{_owner!.Id:N}");
                _parent._build.Wire(value, pass, null);
                value = new(pass, null);
            }
            _parent!._build.Wire(value, _owner!.Id, IsSpawnable ? SpawnableGroupSchema.PortId(id) : GroupBoundarySchema.InputPortId(id));
            return new(id, null);
        }
    }
}
