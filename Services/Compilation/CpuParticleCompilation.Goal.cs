using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

// Particle Goal (#99, docs/design/particle-goal.md). Per-particle Target, Target Color, Home and Source Color (#102,
// docs/design/morph-colors.md) live in
// custom channels placed after the user's custom channels and the Point Set Location, exactly as the
// Location does, so the CPU particle format is unchanged. Spring and Arrive lower to ordinary math nodes.
public static partial class CpuParticleCompilation
{
    // Goal attributes: Stage Input / Output pin, width in custom channels.
    internal const int GoalTarget = 0, GoalTargetColor = 1, GoalHome = 2, GoalSourceColor = 3;
    private static readonly string[] GoalPorts = ["target", "targetColor", "home", "sourceColor"];
    private static readonly int[] GoalWidths = [3, 4, 3, 4];
    private static bool IsColorGoal(int goal) => goal is GoalTargetColor or GoalSourceColor;
    // Compile-time placeholders (no node definition); AssignGoalSlots replaces them before the VM compiles.
    internal const string GoalReadKind = "CpuParticleGoalRead";
    internal const string GoalWriteKind = "CpuParticleGoalWrite";
    private const string EasingEnum = "enum:74305ac1-91b2-4c33-8d44-00000000013a";
    private const double MinimumGoalTime = 1e-6;

    internal static int GoalIndex(string? port) => port is null ? -1 : Array.IndexOf(GoalPorts, port);

    private static Guid GoalId(Guid node, string role) =>
        new(SHA256.HashData(Encoding.UTF8.GetBytes($"LiberaFx.Cpu.Goal.v1:{node:D}:{role}")).AsSpan(0, 16), true);

    internal static GraphNodeSnapshot GoalPlaceholder(bool write, Guid id, GraphNodeSnapshot near, int goal) =>
        new(id, new GraphNodeKind(write ? GoalWriteKind : GoalReadKind), write ? "Goal write" : "Goal read", near.X, near.Y,
            write ? "Signal" : IsColorGoal(goal) ? "Color" : "FloatX3",
            write ? GraphPortCategory.Signal : GraphPortCategory.Parameter,
            Parameters: [new NodeParameterSnapshot("goal", "int", JsonSerializer.SerializeToElement(goal))]);

    private static bool IsGoalPlaceholder(GraphNodeSnapshot node) => node.Kind.Value is GoalReadKind or GoalWriteKind;
    private static int GoalOf(GraphNodeSnapshot node) => node.Parameters!.Single(parameter => parameter.Id == "goal").Value.GetInt32();

    /// <summary>Adds lowered nodes beside one authored node; ids derive from the authored node and a role.</summary>
    private sealed class GoalBuilder(GraphNodeSnapshot near, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
    {
        public readonly record struct Source(Guid Node, string? Port);

        public Guid Node(string kind, string role, params (string Id, string Type, object Value)[] parameters)
        {
            var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))
                ?? throw new InvalidOperationException($"Missing node definition {kind}.");
            var id = GoalId(near.Id, role);
            nodes.Add(new GraphNodeSnapshot(id, definition.Kind, definition.Name, near.X, near.Y, definition.PortType, definition.PortCategory,
                Parameters: parameters.Length == 0 ? null : parameters.Select(parameter =>
                    new NodeParameterSnapshot(parameter.Id, parameter.Type, JsonSerializer.SerializeToElement(parameter.Value))).ToArray()));
            return id;
        }

        public static Source Output(Guid node, string kind) =>
            new(node, GraphNodeDefinition.Find(new GraphNodeKind(kind))?.OutputPorts?.FirstOrDefault()?.Id);

        public void Wire(Source source, Guid target, string port) => edges.Add(new(source.Node, target, port, source.Port));

        public Source Op(string kind, string role, params (string Port, Source Value)[] inputs)
        {
            var id = Node(kind, role);
            foreach (var (port, value) in inputs) Wire(value, id, port);
            return Output(id, kind);
        }

        public Source Constant(string role, double value) => Output(Node("Float", role, ("value", "float", value)), "Float");
        public Source Read(string kind, string role) => Output(Node(kind, role), kind);

        public Source Goal(int goal)
        {
            var id = GoalId(near.Id, "goal-" + GoalPorts[goal]);
            if (!nodes.Any(node => node.Id == id)) nodes.Add(GoalPlaceholder(false, id, near, goal));
            return new(id, "value");
        }
    }

    private static bool IsGoalNode(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) is "CpuParticleSpring" or "CpuParticleArrive";

    private static bool HasInput(GraphSnapshot graph, GraphNodeSnapshot node, string port) =>
        graph.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == port);

    /// <summary>Whether a stage reads Home: a Stage Input Home pin, a Spring pulling home, or an Arrive starting there.</summary>
    internal static bool GoalReadsHome(GraphSnapshot graph) => graph.Nodes.Any(node => CpuParticleSchema.Name(node.Kind) switch
    {
        "CpuParticleAttributesInput" => graph.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "home"),
        "CpuParticleSpring" => !HasInput(graph, node, "target") && (int)Math.Round(Number(node, "goal")) != GoalTarget, // enum: 0 Target, 1 Home
        "CpuParticleArrive" => !HasInput(graph, node, "start"),
        _ => false
    });

    internal static bool GoalWritesHome(GraphSnapshot graph) => graph.Nodes.Any(node =>
        CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput" && HasInput(graph, node, "home"));

    /// <summary>#102: whether a stage reads Source Color (a Stage Input pin, or an Arrive Color with no Start Color).</summary>
    internal static bool GoalReadsSourceColor(GraphSnapshot graph) => graph.Nodes.Any(node => CpuParticleSchema.Name(node.Kind) switch
    {
        "CpuParticleAttributesInput" => graph.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "sourceColor"),
        "CpuParticleArrive" => graph.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "color") &&
            !HasInput(graph, node, "startColor"),
        _ => false
    });

    internal static bool GoalWritesSourceColor(GraphSnapshot graph) => graph.Nodes.Any(node =>
        CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput" && HasInput(graph, node, "sourceColor"));

    /// <summary>
    /// #102 Source Color records the colour Spawn leaves: each Spawn Stage Output that writes Color also writes the same
    /// value to Source Color; when none does, the first Spawn Stage Output records the particle's current Color.
    /// </summary>
    internal static GraphSnapshot RecordGoalSourceColor(GraphSnapshot spawn)
    {
        var outputs = spawn.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput").ToArray();
        if (outputs.Length == 0)
            throw new InvalidDataException("Source Color records the colour Spawn leaves; Spawn needs a Particle Stage Output.");
        var writes = spawn.Connections.Where(edge => edge.TargetPortId == "color" && outputs.Any(node => node.Id == edge.TargetNodeId)).ToArray();
        if (writes.Length != 0)
            return spawn with { Connections = [.. spawn.Connections, .. writes.Select(edge => edge with { TargetPortId = "sourceColor" })] };
        var first = outputs[0];
        var definition = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleColor"))!;
        var read = new GraphNodeSnapshot(GoalId(first.Id, "sourceColor-read"), definition.Kind, definition.Name, first.X, first.Y,
            definition.PortType, definition.PortCategory);
        return spawn with
        {
            Nodes = [.. spawn.Nodes, read],
            Connections = [.. spawn.Connections, new GraphConnectionSnapshot(read.Id, first.Id, "sourceColor",
                definition.OutputPorts?.FirstOrDefault()?.Id)]
        };
    }

    /// <summary>
    /// Home records the position Spawn writes: each Spawn Stage Output that writes Position also writes
    /// the same value to Home. Used when a stage reads Home and Spawn does not write it itself.
    /// </summary>
    internal static GraphSnapshot RecordGoalHome(GraphSnapshot spawn)
    {
        var writes = spawn.Connections.Where(edge => edge.TargetPortId == "position" && spawn.Nodes.Any(node =>
            node.Id == edge.TargetNodeId && CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput")).ToArray();
        if (writes.Length == 0)
            throw new InvalidDataException("Home records the position Spawn writes. Connect Position on Spawn's Particle Stage Output, or connect Home there yourself.");
        return spawn with { Connections = [.. spawn.Connections, .. writes.Select(edge => edge with { TargetPortId = "home" })] };
    }

    /// <summary>Spring and Arrive become math nodes; unconnected pins read the particle (and its goals).</summary>
    private static GraphSnapshot LowerGoalNodes(GraphSnapshot graph)
    {
        var goals = graph.Nodes.Where(IsGoalNode).ToArray();
        if (goals.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !IsGoalNode(node)).ToList();
        var edges = graph.Connections.ToList();
        foreach (var node in goals)
        {
            var b = new GoalBuilder(node, nodes, edges);
            var incoming = edges.Where(edge => edge.TargetNodeId == node.Id).ToArray();
            GoalBuilder.Source Input(string port, Func<GoalBuilder.Source> fallback) =>
                incoming.FirstOrDefault(edge => edge.TargetPortId == port) is { } edge ? new(edge.SourceNodeId, edge.SourcePortId) : fallback();
            var colorUsed = edges.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "color");
            var outputs = CpuParticleSchema.Name(node.Kind) == "CpuParticleSpring" ? LowerSpring(node, b, Input) : LowerArrive(node, b, Input, colorUsed);
            edges.RemoveAll(edge => edge.TargetNodeId == node.Id);
            for (var index = 0; index < edges.Count; index++)
            {
                var edge = edges[index];
                if (edge.SourceNodeId != node.Id) continue;
                var output = outputs[edge.SourcePortId ?? outputs.Keys.First()];
                edges[index] = edge with { SourceNodeId = output.Node, SourcePortId = output.Port };
            }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }

    // Implicit-Euler damped spring (docs/design/particle-goal.md): k = max(stiffness, 0), c = 2 max(ratio, 0) sqrt(k),
    // a = (k (target - p) - (c + dt k) v) / (1 + dt c + dt^2 k); Velocity = v + a dt. A ratio of 1 arrives without overshoot.
    private static Dictionary<string, GoalBuilder.Source> LowerSpring(GraphNodeSnapshot node, GoalBuilder b,
        Func<string, Func<GoalBuilder.Source>, GoalBuilder.Source> input)
    {
        var goal = (int)Math.Round(Number(node, "goal")) == GoalTarget ? GoalTarget : GoalHome;
        var target = input("target", () => b.Goal(goal));
        var position = input("position", () => b.Read("CpuParticlePosition", "position"));
        var velocity = input("velocity", () => b.Read("CpuParticleVelocity", "velocity"));
        var dt = input("delta", () => b.Read("CpuParticleStepDelta", "delta"));
        var stiffness = input("stiffness", () => b.Constant("stiffness", Number(node, "stiffness")));
        var ratio = input("dampingRatio", () => b.Constant("dampingRatio", Number(node, "dampingRatio")));
        var zero = b.Constant("zero", 0);
        var k = b.Op("Max", "k", ("a", stiffness), ("b", zero));
        var zeta = b.Op("Max", "zeta", ("a", ratio), ("b", zero));
        var c = b.Op("Multiply", "c", ("a", b.Op("Multiply", "zetaRoot", ("a", zeta), ("b", b.Op("Sqrt", "root", ("a", k))))),
            ("b", b.Constant("two", 2)));
        var damping = b.Op("Add", "damping", ("a", c), ("b", b.Op("Multiply", "dtk", ("a", dt), ("b", k))));
        var denominator = b.Op("Add", "denominator", ("a", b.Op("Multiply", "dtDamping", ("a", dt), ("b", damping))),
            ("b", b.Constant("one", 1)));
        GoalBuilder.Source Vector(string role, GoalBuilder.Source scalar) => b.Op("ScalarToVector3", role, ("a", scalar));
        var pull = b.Op("MultiplyVector3", "pull", ("a", b.Op("SubtractVector3", "offset", ("a", target), ("b", position))),
            ("b", Vector("kVector", k)));
        var drag = b.Op("MultiplyVector3", "drag", ("a", velocity), ("b", Vector("dampingVector", damping)));
        var acceleration = b.Op("DivideVector3", "acceleration", ("a", b.Op("SubtractVector3", "force", ("a", pull), ("b", drag))),
            ("b", Vector("denominatorVector", denominator)));
        var newVelocity = b.Op("AddVector3", "newVelocity", ("a", velocity),
            ("b", b.Op("MultiplyVector3", "deltaVelocity", ("a", acceleration), ("b", Vector("dtVector", dt)))));
        return new(StringComparer.Ordinal) { ["acceleration"] = acceleration, ["velocity"] = newVelocity };
    }

    // Arrive: Progress = Ease(saturate(time / max(arrival, 1e-6) + (arrival < 1e-6))); Position = lerp(start, target, Progress).
    // #102 Color = lerp(start colour, target colour, saturate(Progress)), built only when the Color output is used.
    private static Dictionary<string, GoalBuilder.Source> LowerArrive(GraphNodeSnapshot node, GoalBuilder b,
        Func<string, Func<GoalBuilder.Source>, GoalBuilder.Source> input, bool colorUsed)
    {
        var start = input("start", () => b.Goal(GoalHome));
        var target = input("target", () => b.Goal(GoalTarget));
        var time = input("time", () => (int)Math.Round(Number(node, "timeMode")) == 1
            ? b.Op("Divide", "normalizedAge", ("a", b.Read("CpuParticleAge", "age")),
                ("b", b.Op("Max", "life", ("a", b.Read("CpuParticleLife", "lifeRead")), ("b", b.Constant("lifeFloor", MinimumGoalTime)))))
            : b.Read("CpuParticleAge", "age"));
        var arrival = input("arrivalTime", () => b.Constant("arrivalTime", Number(node, "arrivalTime")));
        var duration = b.Op("Max", "duration", ("a", arrival), ("b", b.Constant("durationFloor", MinimumGoalTime)));
        // A zero (or negative) arrival time has already arrived, even at age 0: add 1 - step(arrival, floor).
        var instant = b.Op("Subtract", "instant", ("a", b.Constant("instantOne", 1)),
            ("b", b.Op("Step", "timed", ("a", arrival), ("b", b.Constant("instantFloor", MinimumGoalTime)))));
        var linear = b.Op("Saturate", "linear", ("a", b.Op("Add", "ratioOrInstant",
            ("a", b.Op("Divide", "ratio", ("a", time), ("b", duration))), ("b", instant))));
        var easeId = b.Node("Ease", "ease", ("type", EasingEnum, Parameter(node, "ease").Clone()));
        b.Wire(linear, easeId, "t");
        var progress = GoalBuilder.Output(easeId, "Ease");
        var position = b.Op("LerpVector3", "position", ("a", start), ("b", target), ("c", progress));
        var result = new Dictionary<string, GoalBuilder.Source>(StringComparer.Ordinal) { ["position"] = position, ["progress"] = progress };
        if (!colorUsed) return result;
        var startColor = b.Op("ColorToVector4", "startColorVector", ("a", input("startColor", () => b.Goal(GoalSourceColor))));
        var targetColor = b.Op("ColorToVector4", "targetColorVector", ("a", input("targetColor", () => b.Goal(GoalTargetColor))));
        var colorProgress = b.Op("Saturate", "colorProgress", ("a", progress));
        var blend = b.Op("LerpVector4", "color", ("a", startColor), ("b", targetColor), ("c", colorProgress));
        result["color"] = b.Op("Vector4ToColor", "colorValue", ("a", blend));
        return result;
    }

    /// <summary>
    /// Places the goals both stages use after <paramref name="customCount"/> (Target 3, Target Color 4, Home 3,
    /// Source Color 4 channels, in that order, only those used) and expands the placeholders into custom reads and writes.
    /// </summary>
    private static GraphSnapshot[] AssignGoalSlots(GraphSnapshot[] stages, ref int customCount)
    {
        var used = stages.SelectMany(stage => stage.Nodes).Where(IsGoalPlaceholder).Select(GoalOf).ToHashSet();
        if (used.Count == 0) return stages;
        var slots = new int[GoalPorts.Length];
        for (var goal = 0; goal < GoalPorts.Length; goal++)
        {
            if (!used.Contains(goal)) continue;
            slots[goal] = customCount;
            customCount += GoalWidths[goal];
        }
        return stages.Select(stage => ExpandGoals(stage, slots)).ToArray();
    }

    private static GraphSnapshot ExpandGoals(GraphSnapshot graph, int[] slots)
    {
        var placeholders = graph.Nodes.Where(IsGoalPlaceholder).ToArray();
        if (placeholders.Length == 0) return graph;
        var nodes = graph.Nodes.Where(node => !IsGoalPlaceholder(node)).ToList();
        var edges = graph.Connections.ToList();
        foreach (var placeholder in placeholders)
        {
            var goal = GoalOf(placeholder);
            var width = GoalWidths[goal];
            var color = IsColorGoal(goal);
            var b = new GoalBuilder(placeholder, nodes, edges);
            if (placeholder.Kind.Value == GoalReadKind)
            {
                var compose = b.Node("ComposeVector4", "compose");
                for (var i = 0; i < width; i++)
                {
                    var read = b.Node("CpuParticleCustomRead", "read" + i, ("slot", "int", slots[goal] + i));
                    b.Wire(GoalBuilder.Output(read, "CpuParticleCustomRead"), compose, "rgba"[i].ToString());
                }
                var resultKind = color ? "Vector4ToColor" : "Vector4ToVector3";
                var result = b.Op(resultKind, "value", ("a", GoalBuilder.Output(compose, "ComposeVector4")));
                for (var index = 0; index < edges.Count; index++)
                    if (edges[index].SourceNodeId == placeholder.Id)
                        edges[index] = edges[index] with { SourceNodeId = result.Node, SourcePortId = result.Port };
                continue;
            }
            var valueEdge = edges.Single(edge => edge.TargetNodeId == placeholder.Id && edge.TargetPortId == "value");
            edges.Remove(valueEdge);
            var value = new GoalBuilder.Source(valueEdge.SourceNodeId, valueEdge.SourcePortId);
            if (color) value = b.Op("ColorToVector4", "vector", ("a", value));
            var splitKind = color ? "BreakVector4" : "BreakVector3";
            var split = b.Node(splitKind, "split");
            b.Wire(value, split, "a");
            var writes = new Guid[width];
            for (var i = 0; i < width; i++)
            {
                writes[i] = b.Node("CpuParticleCustomWrite", "write" + i, ("slot", "int", slots[goal] + i));
                b.Wire(new(split, "xyzw"[i].ToString()), writes[i], "value");
                if (i > 0) edges.Add(new(writes[i - 1], writes[i], "signal", "then"));
            }
            for (var index = 0; index < edges.Count; index++)
            {
                var edge = edges[index];
                if (edge.TargetNodeId == placeholder.Id && edge.TargetPortId == "signal")
                    edges[index] = edge with { TargetNodeId = writes[0] };
                else if (edge.SourceNodeId == placeholder.Id && edge.SourcePortId == "then")
                    edges[index] = edge with { SourceNodeId = writes[^1] };
            }
        }
        return graph with { Nodes = nodes.ToArray(), Connections = edges.ToArray() };
    }
}
