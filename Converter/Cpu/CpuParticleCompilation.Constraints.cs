using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// Constraint domain (#108, #193; docs/design/constraint-domain.md). The Constraint Solver node lowers to the runtime op
// CpuParticleConstraintRuntime (0xC1) in the Update program; its parameters travel as four Vector4 constants. Its links
// come from Topology: the ◆ names it picks (Stretch, and optionally Bend) are built by hidden Topology Points sets of the
// scope's Point Set table (ConstraintTopologies), and the op names those sets by index. The solver's per-particle state
// takes five custom channels after every other channel: PrevPosition 3, InvMass 1, Tension 1. A system that uses RestScale
// has one more, just before them, and a runtime node of its own (ConstraintScaledRuntimeKind).
public static partial class CpuParticleCompilation
{
    internal const string ConstraintSolverKind = "CpuParticleConstraintSolver";
    internal const string ConstraintRuntimeKind = "CpuParticleConstraintRuntime";
    internal const string ConstraintScaledRuntimeKind = "CpuParticleConstraintRuntimeScaled";
    // Compile-time placeholders for the InvMass, RestScale and Tension pins (no node definition); AssignConstraintSlots replaces them.
    internal const string InvMassReadKind = "CpuParticleInvMassRead";
    internal const string InvMassWriteKind = "CpuParticleInvMassWrite";
    internal const string RestScaleReadKind = "CpuParticleRestScaleRead";
    internal const string RestScaleWriteKind = "CpuParticleRestScaleWrite";
    internal const string TensionReadKind = "CpuParticleTensionRead";
    internal const int ConstraintChannels = 5;
    internal const int ConstraintInvMassChannel = 3, ConstraintTensionChannel = 4;
    internal const int MaximumConstraintIterations = 32, MaximumConstraintSubsteps = 8;

    internal static GraphNodeSnapshot InvMassPlaceholder(bool write, Guid id, GraphNodeSnapshot near) =>
        new(id, new GraphNodeKind(write ? InvMassWriteKind : InvMassReadKind), write ? "InvMass write" : "InvMass read", near.X, near.Y,
            write ? "Signal" : "Float", write ? GraphPortCategory.Signal : GraphPortCategory.Parameter);

    internal static GraphNodeSnapshot RestScalePlaceholder(bool write, Guid id, GraphNodeSnapshot near) =>
        new(id, new GraphNodeKind(write ? RestScaleWriteKind : RestScaleReadKind), write ? "RestScale write" : "RestScale read", near.X, near.Y,
            write ? "Signal" : "Float", write ? GraphPortCategory.Signal : GraphPortCategory.Parameter);

    internal static GraphNodeSnapshot TensionPlaceholder(Guid id, GraphNodeSnapshot near) =>
        new(id, new GraphNodeKind(TensionReadKind), "Tension read", near.X, near.Y, "Float", GraphPortCategory.Parameter);

    internal const string ConstraintShapeKind = "CpuParticleConstraintShape";
    private static bool IsConstraintShape(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) == ConstraintShapeKind;

    private static bool IsConstraintSolver(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) == ConstraintSolverKind;

    /// <summary>The Constraint Solver in a CPU particle system's Constraint graph, or null.</summary>
    internal static GraphNodeSnapshot? FindConstraintSolver(GraphNodeSnapshot system) =>
        GraphLayers.ParticleConstraint(system)?.ChildGraph?.Nodes.FirstOrDefault(IsConstraintSolver);

    /// <summary>Whether the system's Constraint Solver links with ◆ <paramref name="topology"/> and can break its links.</summary>
    internal static bool ConstraintTears(GraphNodeSnapshot system, string topology) =>
        FindConstraintSolver(system) is { } solver && new[] { "stretchTopology", "bendTopology" }.Any(id => ParameterText(solver, id, "").Trim() == topology) &&
        PointSetTable.EffectiveValue(solver, "breakStretch") is { ValueKind: JsonValueKind.Number } stretch && stretch.GetDouble() > 0;

    private static bool IsRestScalePlaceholder(GraphNodeSnapshot node) => node.Kind.Value is RestScaleReadKind or RestScaleWriteKind;
    private static bool IsConstraintPlaceholder(GraphNodeSnapshot node) =>
        node.Kind.Value is InvMassReadKind or InvMassWriteKind or TensionReadKind || IsRestScalePlaceholder(node);

    private static bool UsesConstraintChannel(GraphSnapshot stage) => stage.Nodes.Any(node => CpuParticleSchema.Name(node.Kind) switch
    {
        "CpuParticleAttributesInput" => stage.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId is "invMass" or "restScale" or "tension"),
        "CpuParticleAttributesOutput" => HasInput(stage, node, "invMass") || HasInput(stage, node, "restScale"),
        _ => false
    });

    /// <summary>The name of the hidden Topology Points set that builds branch <paramref name="branch"/> of ◆ topology's links.</summary>
    public static string ConstraintPointSetName(string topology, int branch) => $"{LiberaTag.InternalRoot}.constraint.{topology}#{branch}";
    // The most merged branches one link topology may have (the op packs the counts into one lane).
    internal const int MaximumConstraintBranches = 64;

    /// <summary>
    /// The ◆ topologies the scope's Constraint Solvers link with (Stretch and Bend), once each, in the order of the CPU
    /// particle systems: PointSetTable.Extract adds a hidden Topology Points set for each merged branch (a Merge of a Chain
    /// and a Custom Topology links both ways), consecutive in the table.
    /// </summary>
    public static IReadOnlyList<(string Name, string Topology, int Branch)> ConstraintTopologies(GraphSnapshot root)
    {
        var names = new List<string>();
        void Scan(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
            {
                if (IsConstraintSolver(node))
                    foreach (var id in new[] { "stretchTopology", "bendTopology" })
                    {
                        var name = ParameterText(node, id, "").Trim();
                        if (name.Length > 0 && !names.Contains(name, StringComparer.Ordinal)) names.Add(name);
                    }
                if (node.ChildGraph is { } child) Scan(child);
            }
        }
        foreach (var system in root.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)))
            if (system.ChildGraph is { } child) Scan(child);
        RejectSpawnedConstraints(root, root, spawned: false);
        foreach (var name in PointSetConstraintCompilation.Topologies(root))
            if (!names.Contains(name, StringComparer.Ordinal)) names.Add(name);
        if (names.Count == 0) return [];
        return names.SelectMany(name => Enumerable.Range(0, Math.Clamp(TopologyLayer.BranchCount(root, name), 0, MaximumConstraintBranches))
            .Select(branch => (ConstraintPointSetName(name, branch), name, branch))).ToArray();
    }

    // The links are built for the effect's own particles only, so say that instead of "there is no topology" (#369).
    private static void RejectSpawnedConstraints(GraphSnapshot root, GraphSnapshot scope, bool spawned)
    {
        foreach (var node in scope.Nodes)
        {
            if (node.ChildGraph is not { } child) continue;
            if (spawned && CpuParticleSchema.IsContainer(node.Kind) && SolverTopology(child) is { } topology && TopologyLayer.BranchCount(root, topology) > 0)
                throw new InvalidDataException($"CPU particle '{node.Name}' has a Constraint Solver (links ◆ {topology}). That is not supported inside a Spawnable Group or an Effect node yet; place the particle directly in the effect.");
            RejectSpawnedConstraints(root, child, spawned || node.Kind == GraphNodeKind.SpawnableGroup);
        }
    }

    private static string? SolverTopology(GraphSnapshot graph) => graph.Nodes.Select(node =>
        IsConstraintSolver(node) ? ParameterText(node, "stretchTopology", "").Trim() is { Length: > 0 } name ? name : null
            : node.ChildGraph is { } child ? SolverTopology(child) : null).FirstOrDefault(name => name is not null);

    private readonly record struct ConstraintSetup(string Stretch, string Bend, int Iterations, int Substeps,
        double Compliance, double BendCompliance, double Damping, double BreakStretch, double CollideRadius, double CollideFriction);

    private static ConstraintSetup ConstraintSettings(GraphNodeSnapshot solver)
    {
        int Whole(string id, int minimum, int maximum, string label)
        {
            var value = Parameter(solver, id);
            var number = value.ValueKind == JsonValueKind.Number ? value.GetDouble() : double.NaN;
            if (!double.IsFinite(number) || Math.Truncate(number) != number || number < minimum || number > maximum)
                throw new InvalidDataException($"Constraint Solver {label} must be a whole number from {minimum} to {maximum}.");
            return (int)number;
        }
        double Real(string id, string label, bool signed = false)
        {
            var value = Parameter(solver, id);
            var number = value.ValueKind == JsonValueKind.Number ? value.GetDouble() : double.NaN;
            if (!double.IsFinite(number) || (!signed && number < 0))
                throw new InvalidDataException(signed ? $"Constraint Solver {label} must be a finite number." : $"Constraint Solver {label} must be 0 or more.");
            return number;
        }
        var stretch = ParameterText(solver, "stretchTopology", "").Trim();
        if (stretch.Length == 0)
            throw new InvalidDataException("Constraint Solver needs its links: pick a ◆ topology of this particle under Stretch links. Build one in the particle's Topology Graph, for example Source → Chain → Topology Output.");
        var bend = ParameterText(solver, "bendTopology", "").Trim();
        if (bend == stretch) throw new InvalidDataException($"Constraint Solver: ◆ {stretch} is picked as both Stretch and Bend links. Pick a different topology for Bend, or none.");
        var damping = Real("damping", "Damping");
        if (damping > 1) throw new InvalidDataException("Constraint Solver Damping must be from 0 to 1.");
        var breakStretch = Real("breakStretch", "Break Stretch");
        if (breakStretch is > 0 and <= 1)
            throw new InvalidDataException("Constraint Solver Break Stretch is 0 (never break) or above 1 (the stretch ratio that breaks a link).");
        var friction = Real("collideFriction", "Collide friction");
        if (friction > 1) throw new InvalidDataException("Constraint Solver Collide friction must be from 0 to 1.");
        return new(stretch, bend,
            Whole("iterations", 1, MaximumConstraintIterations, "Iterations"), Whole("substeps", 1, MaximumConstraintSubsteps, "Substeps"),
            Real("compliance", "Compliance"), Real("bendCompliance", "Bend Compliance"), damping, breakStretch,
            Real("collideRadius", "Collide radius"), friction);
    }

    /// <summary>
    /// The particle's Constraint graph (#193): its solver goes behind the Update stage, where the runtime takes its settings
    /// (op 0xC1) before it solves the whole system, and the Constraint Shapes above it become the solver's list, top to bottom.
    /// Without a solver there is no Constraint, and nothing may use its channels.
    /// </summary>
    private static GraphSnapshot LowerConstraintLayer(GraphNodeSnapshot system, GraphSnapshot spawn, GraphSnapshot update,
        Dictionary<string, IReadOnlyList<LiberaFx.Converter.Gpu.ConstraintShape>> solverShapes)
    {
        var layer = GraphLayers.ParticleConstraint(system)?.ChildGraph ?? new GraphSnapshot([], []);
        var solvers = layer.Nodes.Where(IsConstraintSolver).ToArray();
        if (solvers.Length > 1)
            throw new InvalidDataException($"The Constraint of '{system.Name}' has one Constraint Solver. Remove the extra ones.");
        if (solvers.Length == 0)
        {
            if (layer.Nodes.FirstOrDefault(IsConstraintShape) is { } lone)
                throw new InvalidDataException($"'{lone.Name}' belongs to a Constraint Solver. Add a Constraint Solver below it in the Constraint of '{system.Name}', or remove the shape.");
            if (UsesConstraintChannel(spawn) || UsesConstraintChannel(update))
                throw new InvalidDataException($"InvMass, RestScale and Tension belong to the Constraint Solver. Add a Constraint Solver to the Constraint of '{system.Name}', or disconnect them.");
            return update;
        }
        var solver = solvers[0];
        var setup = ConstraintSettings(solver);
        var nodes = layer.Nodes.ToDictionary(node => node.Id);
        var shapes = new List<GraphNodeSnapshot>();
        for (var below = solver.Id; layer.Connections.FirstOrDefault(edge => edge.TargetNodeId == below) is { } edge &&
             nodes.TryGetValue(edge.SourceNodeId, out var above) && IsConstraintShape(above) && !shapes.Contains(above); below = above.Id)
            shapes.Insert(0, above);
        if (layer.Nodes.FirstOrDefault(node => IsConstraintShape(node) && !shapes.Contains(node)) is { } loose)
            throw new InvalidDataException($"Connect '{loose.Name}' in the Constraint of '{system.Name}': the cards run from shape to shape down to the Constraint Solver.");
        if (shapes.Count > 0)
            solverShapes[ConstraintPointSetName(setup.Stretch, 0)] =
                PointSetConstraintCompilation.ReadShapes(shapes, $"the Constraint Solver of '{system.Name}'");
        return update with
        {
            Nodes = [.. update.Nodes, solver],
            Connections = [.. update.Connections, new GraphConnectionSnapshot(UpdateEnd(system, update), solver.Id, "signal", "then")]
        };
    }

    // The last Particle Stage Output that Update's Stage Event reaches, or the event itself. A stage has no branches: a node
    // whose Signal arrives runs for every particle, so the solver gets its settings wherever it hangs.
    private static Guid UpdateEnd(GraphNodeSnapshot system, GraphSnapshot update)
    {
        var start = update.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleStageEvent")
            ?? throw new InvalidDataException($"The Constraint of '{system.Name}' needs the Update event in its Update stage.");
        var nodes = update.Nodes.ToDictionary(node => node.Id);
        var end = start.Id;
        var seen = new HashSet<Guid> { start.Id };
        var open = new Queue<Guid>(seen);
        while (open.TryDequeue(out var id))
        {
            if (CpuParticleSchema.Name(nodes[id].Kind) == "CpuParticleAttributesOutput") end = id;
            foreach (var edge in update.Connections.Where(edge => edge.SourceNodeId == id && edge.TargetPortId == "signal"))
                if (seen.Add(edge.TargetNodeId)) open.Enqueue(edge.TargetNodeId);
        }
        return end;
    }

    // The table index of the first hidden set that builds ◆ topology and their count (one a merged branch), each checked
    // to be a rule with point pairs over this system.
    private static (int First, int Count) ConstraintSource(string topology, string role, Guid system, PointSetTable table, HashSet<string> used)
    {
        var first = table.IndexOf(ConstraintPointSetName(topology, 0));
        if (first < 0)
            throw new InvalidDataException($"Constraint Solver {role} links: there is no topology ◆ {topology}. Pick one from this particle's Topology Graph.");
        var count = 0;
        while (first + count < table.Sets.Count && table.Sets[first + count].Name == ConstraintPointSetName(topology, count))
        {
            var set = table.Sets[first + count];
            if (set.TopologyRoute is not { } route) throw new InvalidDataException($"Constraint Solver {role} links: ◆ {topology} is not built.");
            if (route.System != system || route.Gpu)
                throw new InvalidDataException($"Constraint Solver {role} links: ◆ {topology} joins other points. Pick a topology whose Source is this particle.");
            if (route.Rule is "trail" or "radial")
                throw new InvalidDataException($"Constraint Solver {role} links: ◆ {topology} uses a {(route.Rule == "trail" ? "Trail" : "Radial")}, which joins no particle pairs. Use Chain, Point Order, Spatial, Shortest Path, Propagation, Sequential or Custom Topology.");
            used.Add(set.Name);
            count++;
        }
        return (first, count);
    }

    /// <summary>
    /// Places the solver's five channels after <paramref name="customCount"/> when Update holds a Constraint Solver,
    /// lowers it to the runtime op and turns the InvMass, RestScale and Tension pins into custom reads and writes.
    /// The runtime finds the channels at customCount − 5 and checks the op's base against it; RestScale, only when a stage
    /// uses it, is the channel before them.
    /// </summary>
    private static GraphSnapshot[] AssignConstraintSlots(GraphSnapshot[] stages, ref int customCount, Guid system, PointSetTable table,
        HashSet<string> used)
    {
        if (!stages.Any(stage => stage.Nodes.Any(IsConstraintSolver))) return stages;
        var scaled = stages.Any(stage => stage.Nodes.Any(IsRestScalePlaceholder));
        var first = customCount + (scaled ? 1 : 0);
        customCount = first + ConstraintChannels;
        return stages.Select(stage => ExpandConstraints(stage, first, scaled, system, table, used)).ToArray();
    }

    private static GraphSnapshot ExpandConstraints(GraphSnapshot graph, int first, bool scaled, Guid system, PointSetTable table, HashSet<string> used)
    {
        if (!graph.Nodes.Any(node => IsConstraintSolver(node) || IsConstraintPlaceholder(node))) return graph;
        var invMass = JsonSerializer.SerializeToElement(first + ConstraintInvMassChannel);
        var restScale = JsonSerializer.SerializeToElement(first - 1);
        var tension = JsonSerializer.SerializeToElement(first + ConstraintTensionChannel);
        var read = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleCustomRead"))!;
        var write = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleCustomWrite"))!;
        var runtime = GraphNodeDefinition.Find(new GraphNodeKind(scaled ? ConstraintScaledRuntimeKind : ConstraintRuntimeKind))!;
        // Same node ids: the placeholders' and the solver's edges (signal, value, then) keep working.
        return graph with
        {
            Nodes = graph.Nodes.Select(node =>
            {
                if (node.Kind.Value is InvMassReadKind or RestScaleReadKind or TensionReadKind)
                    return new GraphNodeSnapshot(node.Id, read.Kind, read.Name, node.X, node.Y, read.PortType, read.PortCategory,
                        Parameters: [new NodeParameterSnapshot("slot", "int", node.Kind.Value switch { TensionReadKind => tension, RestScaleReadKind => restScale, _ => invMass })]);
                if (node.Kind.Value is InvMassWriteKind or RestScaleWriteKind)
                    return new GraphNodeSnapshot(node.Id, write.Kind, write.Name, node.X, node.Y, write.PortType, write.PortCategory,
                        Parameters: [new NodeParameterSnapshot("slot", "int", node.Kind.Value == RestScaleWriteKind ? restScale : invMass)]);
                if (!IsConstraintSolver(node)) return node;
                var setup = ConstraintSettings(node);
                var stretch = ConstraintSource(setup.Stretch, "Stretch", system, table, used);
                var bend = setup.Bend.Length == 0 ? (First: -1, Count: 0) : ConstraintSource(setup.Bend, "Bend", system, table, used);
                NodeParameterSnapshot Vector(string id, params double[] lanes) => new(id, "vector4", JsonSerializer.SerializeToElement(lanes));
                return new GraphNodeSnapshot(node.Id, runtime.Kind, runtime.Name, node.X, node.Y, runtime.PortType, runtime.PortCategory,
                    Parameters:
                    [
                        // Branch counts: Stretch + 256 × Bend.
                        Vector("layout", stretch.First, bend.First, stretch.Count + 256 * bend.Count, first),
                        Vector("solve", setup.Iterations, setup.Substeps, setup.Compliance, setup.BendCompliance),
                        Vector("response", setup.Damping, setup.BreakStretch, 0, 0),
                        Vector("collide", setup.CollideRadius, setup.CollideFriction, 0, 0)
                    ]);
            }).ToArray()
        };
    }
}
