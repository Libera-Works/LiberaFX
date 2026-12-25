using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    // An Update in which each particle finds its own place by its number and the time. A value is a Pin; a number in a call stands on the node.
    private partial class NumberStage(int count)
    {
        private readonly FireStage _stage = new(true);
        // Each part of the stage is a group: a card with its values as pins. What stands between the groups is only what the stage itself gives and gets.
        private sealed class Part(string title)
        {
            public readonly string Title = title;
            public readonly Builder G = new();
            public readonly Dictionary<Pin, Guid> Inputs = [], Outputs = [];
            public Guid Node;
        }
        private readonly List<Part> _parts = [];
        private readonly Dictionary<Guid, Part> _home = [];
        private readonly List<(Pin From, Action<Guid, string?> Wire)> _between = [];
        private Part _now = null!;
        protected Builder G => _now.G;
        protected Guid Input => _stage.In;
        protected void Home(Guid node) => _home[node] = _now;
        protected void Connect(Pin from, Guid node, string input) => Connect(from, _now, node, input);
        protected void Begin(string title, string text)
        {
            _parts.Add(_now = new(title));
            G.Block(title, text);
        }
        public GraphSnapshot Finish()
        {
            foreach (var (from, _) in _between)
                if (_home.GetValueOrDefault(from.Node) is { } part && !part.Outputs.ContainsKey(from))
                {
                    var output = part.G.Add("GroupOutput" + Type(part.G, from), part.G.Node(from.Node).Name);
                    part.G.Wire(from.Node, output, null, from.Port);
                    part.Outputs[from] = output;
                }
            foreach (var part in _parts) part.Node = _stage.G.AddChild("GraphGroup", part.Title, part.G.Graph);
            foreach (var (from, wire) in _between)
            {
                if (_home.GetValueOrDefault(from.Node) is { } part) wire(part.Node, GroupBoundarySchema.OutputPortId(part.Outputs[from]));
                else wire(from.Node, from.Port);
            }
            return _stage.G.Graph;
        }
        private static string Type(Builder graph, Pin pin)
        {
            var node = graph.Node(pin.Node);
            var type = GraphNodeDefinition.Find(node.Kind)!.OutputPorts?.FirstOrDefault(port => port.Id == pin.Port)?.PortType ?? node.PortType;
            return type.ToString() switch { "FloatX2" => "Vector2", "FloatX3" => "Vector3", "FloatX4" => "Vector4", var other => other };
        }

        protected Pin Make(string kind, string name, params (string Input, object Value)[] inputs)
        {
            static (string, string, object) Typed(string id, object value) => (id, value switch { double[] { Length: 3 } => "vector3", double[] => "vector4", _ => "float" }, value);
            // A group has no pin for a turn, and what the stage gives stands beside the groups.
            var home = kind is "QuaternionAxisAngle" or "CpuParticleEmitterInput" or "CpuParticleInputFloat" ? null : _now;
            var graph = home?.G ?? _stage.G;
            var node = graph.Add(kind, name, [.. inputs.Where(input => input.Value is not Pin).Select(input => Typed(input.Input, input.Value))]);
            if (home is not null) _home[node] = home;
            foreach (var (input, value) in inputs) if (value is Pin from) Connect(from, home, node, input);
            return new(node, GraphNodeDefinition.Find(graph.Node(node).Kind)!.OutputPorts?.FirstOrDefault()?.Id);
        }
        private void Connect(Pin from, Part? home, Guid node, string input)
        {
            var source = _home.GetValueOrDefault(from.Node);
            if (source == home) (home?.G ?? _stage.G).Wire(from.Node, node, input, from.Port);
            else if (home is null) _between.Add((from, (at, port) => _stage.G.Wire(at, node, input, port)));
            else
            {
                if (!home.Inputs.TryGetValue(from, out var pin))
                {
                    var graph = source?.G ?? _stage.G; var type = Type(graph, from);
                    var name = from.Node == _stage.In ? from.Port == "id" ? "Number" : "Age" : graph.Node(from.Node).Name;
                    pin = home.Inputs[from] = type == "Matrix" ? home.G.Add("GroupInput" + type, name) : home.G.Add("GroupInput" + type, name, ("value", type.ToLowerInvariant(), type == "Float" ? 0d : new double[type[^1] - '0']));
                    _between.Add((from, (at, port) => _stage.G.Wire(at, home.Node, GroupBoundarySchema.InputPortId(pin), port)));
                }
                home.G.Wire(pin, node, input);
            }
        }
        protected void Set(string attribute, Pin value) => _between.Add((value, (at, port) => _stage.Set(attribute, at, port)));
        private Pin? _told;
        /// <summary>Sets a value of the material, a Vector 4, one after the other.</summary>
        protected void Tell(string name, Pin value)
        {
            var from = _told ?? new(_stage.Out, "then");
            var set = _stage.G.Add("CpuParticleSetMaterial", "Tell the material: " + name, ("parameterName", "string", name), ("type", "string", "FloatX4"));
            _stage.G.Wire(from.Node, set, "signal", from.Port);
            Connect(value, null, set, "value");
            _told = new(set, "then");
        }
        protected Pin Add(string name, object a, object b) => Make("Add", name, ("a", a), ("b", b));
        protected Pin Less(string name, object a, object b) => Make("Subtract", name, ("a", a), ("b", b));
        protected Pin Times(string name, object a, object b) => Make("Multiply", name, ("a", a), ("b", b));
        protected Pin Mad(string name, object a, object b, object c) => Make("Mad", name, ("a", a), ("b", b), ("c", c));
        protected Pin Mix(string name, object a, object b, object part) => Make("Lerp", name, ("a", a), ("b", b), ("c", part));
        protected Pin Max(string name, object a, object b) => Make("Max", name, ("a", a), ("b", b));
        protected Pin Held(string name, object a, double low, double high) => Make("Clamp", name, ("a", a), ("b", low), ("c", high));
        protected Pin Curve(string name, Pin at, params (double In, double Out)[] keys)
        {
            var curve = G.AddCurve(name, new([.. keys.Select(key => new FCurveKey(Guid.NewGuid(), key.In, key.Out, 0, 0, CurveInterpolation.Cubic))]));
            _home[curve] = _now;
            Connect(at, _now, curve, "time");
            return new(curve, null);
        }
        /// <summary>A soft curve through the keys that never swings past one of them.</summary>
        protected Pin Along(string name, Pin way, params (double In, double Out)[] keys)
        {
            var rise = keys.Zip(keys.Skip(1), (from, to) => (to.Out - from.Out) / (to.In - from.In)).ToArray();
            double Slope(int at) => at == 0 ? rise[0] : at == rise.Length ? rise[^1] : rise[at - 1] * rise[at] <= 0 ? 0 : 2 * rise[at - 1] * rise[at] / (rise[at - 1] + rise[at]);
            var curve = G.AddCurve(name, new([.. keys.Select((key, at) => new FCurveKey(Guid.NewGuid(), key.In, key.Out, Slope(at), Slope(at), CurveInterpolation.Cubic))]));
            _home[curve] = _now;
            Connect(way, _now, curve, "time");
            return new(curve, null);
        }
        /// <summary>Fast at first, then slower: 0 at the time 0, and 1 in the end.</summary>
        protected Pin Brake(string name, object rate, Pin time) =>
            Less(name, 1.0, Make("Exp", name + ": left", ("a", Times(name + ": so far", Times(name + ": rate", rate, -1.0), Max(name + ": from 0", time, 0.0)))));
        /// <summary>From 0 to 1 while the time goes from one to the other, soft at both ends.</summary>
        protected Pin Ease(string name, Pin time, double from, double to) => Curve(name, time, (from, 0), (to, 1));
        protected Pin Table(string name, Func<int, double> value)
        {
            var node = G.AddCurve(name + ", by number", new([.. Enumerable.Range(0, count).Select(at => new FCurveKey(Guid.NewGuid(), at + .5, Math.Round(value(at), 4), 0, 0, CurveInterpolation.Constant))]));
            _home[node] = _now;
            Connect(new(_stage.In, "id"), _now, node, "time");
            return new(node, null);
        }
        protected Pin Chance(string name, double low, double high, double own) => Make("RandomFloat", name, ("min", low), ("max", high), ("nodeSeed", own));
    }
}
