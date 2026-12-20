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

    /// <summary>The Constraint Solver in a CPU particle system's stages, or null.</summary>
    internal static GraphNodeSnapshot? FindConstraintSolver(GraphNodeSnapshot node) =>
        node.ChildGraph is not { } graph ? null
            : graph.Nodes.FirstOrDefault(IsConstraintSolver) ?? graph.Nodes.Select(FindConstraintSolver).FirstOrDefault(found => found is not null);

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
        foreach (var name in PointSetConstraintCompilation.Topologies(root))
            if (!names.Contains(name, StringComparer.Ordinal)) names.Add(name);
        if (names.Count == 0) return [];
        return names.SelectMany(name => Enumerable.Range(0, Math.Clamp(TopologyLayer.BranchCount(root, name), 0, MaximumConstraintBranches))
            .Select(branch => (ConstraintPointSetName(name, branch), name, branch))).ToArray();
    }

    /// <summary>
    /// Checks the Constraint Solver placement and parameters on the flattened Spawn and Update graphs:
    /// Update only, at most one per system, wired into the Update chain, and InvMass, RestScale or Tension only with a solver.
    /// </summary>
    internal static void ValidateConstraints(GraphSnapshot spawn, GraphSnapshot update)
    {
        if (spawn.Nodes.Any(IsConstraintSolver))
            throw new InvalidDataException("Constraint Solver runs in Update only. Move it to the end of the Update stage's chain.");
        if (spawn.Nodes.FirstOrDefault(IsConstraintShape) is { } early)
            throw new InvalidDataException($"'{early.Name}' belongs to the Constraint Solver, which runs in Update. Move it into the Update chain.");
        var solvers = update.Nodes.Where(IsConstraintSolver).ToArray();
        if (solvers.Length > 1)
            throw new InvalidDataException("A CPU particle system has one Constraint Solver. Remove the extra ones from Update.");
        if (solvers.Length == 0)
        {
            if (update.Nodes.FirstOrDefault(IsConstraintShape) is { } lone)
                throw new InvalidDataException($"'{lone.Name}' belongs to a Constraint Solver. Add a Constraint Solver at the end of the Update chain, or remove the shape.");
            if (UsesConstraintChannel(spawn) || UsesConstraintChannel(update))
                throw new InvalidDataException("InvMass, RestScale and Tension belong to the Constraint Solver. Add a Constraint Solver at the end of the Update chain, or disconnect them.");
            return;
        }
        var solver = solvers[0];
        if (!HasInput(update, solver, "signal"))
            throw new InvalidDataException("Connect the Constraint Solver into the Update chain: wire Then of the last Update node (usually Particle Stage Output) to Solve.");
        _ = ConstraintSettings(solver);
    }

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
    /// Takes the Constraint Shape nodes out of the Update graph (each hands its Signal on) and records them, in the order the
    /// Signal reaches them, as the shapes of the system's solver. Every node of a CPU stage runs for every particle: a shape
    /// is a constant of the system wherever it sits in the chain.
    /// </summary>
    private static GraphSnapshot LowerConstraintShapes(GraphSnapshot update, string system,
        Dictionary<string, IReadOnlyList<LiberaFx.Converter.Gpu.ConstraintShape>> solverShapes)
    {
        if (!update.Nodes.Any(IsConstraintShape)) return update;
        var order = new List<GraphNodeSnapshot>();
        var seen = new HashSet<Guid>();
        var nodes = update.Nodes.ToDictionary(node => node.Id);
        void Visit(Guid id)
        {
            if (!seen.Add(id)) return;
            if (IsConstraintShape(nodes[id])) order.Add(nodes[id]);
            foreach (var edge in update.Connections.Where(edge => edge.SourceNodeId == id && edge.TargetPortId == "signal")) Visit(edge.TargetNodeId);
        }
        foreach (var entry in update.Nodes.Where(node => !IsConstraintShape(node) && !HasInput(update, node, "signal"))) Visit(entry.Id);
        if (update.Nodes.FirstOrDefault(node => IsConstraintShape(node) && !seen.Contains(node.Id)) is { } loose)
            throw new InvalidDataException($"Connect '{loose.Name}' into the Update chain: wire Then of an Update node to its Signal.");
        var solver = update.Nodes.Single(IsConstraintSolver);
        solverShapes[ConstraintPointSetName(ParameterText(solver, "stretchTopology", "").Trim(), 0)] =
            PointSetConstraintCompilation.ReadShapes(order, $"the Constraint Solver of '{system}'");
        var connections = update.Connections.ToList();
        foreach (var shape in order)
        {
            var arriving = connections.Where(edge => edge.TargetNodeId == shape.Id).ToArray();
            connections = [.. connections.Where(edge => edge.TargetNodeId != shape.Id).SelectMany(edge => edge.SourceNodeId != shape.Id ? [edge]
                : arriving.Select(before => edge with { SourceNodeId = before.SourceNodeId, SourcePortId = before.SourcePortId }))];
        }
        return update with { Nodes = update.Nodes.Where(node => !IsConstraintShape(node)).ToArray(), Connections = connections };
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
