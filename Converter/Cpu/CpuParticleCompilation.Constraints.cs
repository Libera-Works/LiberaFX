using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// Constraint domain (#108, #193, #469; docs/design/constraint-domain.md). The Constraint cards of a particle's stage Connect
// become a list in its package record: the settings of each solver, its shapes and its links. The links come from the ◆
// topologies it picks (Stretch, and optionally Bend and Tether) from the Topology cards above it, built by hidden Topology Points sets
// of the scope's Point Set table (ConstraintTopologies); the record names those sets by index. The per-particle state takes
// five custom channels after every other channel: PrevPosition 3, InvMass 1, Tension 1. A system that uses RestScale has one
// more, just before them.
public static partial class CpuParticleCompilation
{
    internal const string ConstraintSolverKind = ParticleConnect.SolverKind;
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

    internal const string ConstraintShapeKind = ParticleConnect.ShapeKind;
    private static bool IsConstraintShape(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) == ConstraintShapeKind;

    private static bool IsConstraintSolver(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) == ConstraintSolverKind;

    /// <summary>Whether a Constraint Solver can break its links.</summary>
    internal static bool Breaks(GraphNodeSnapshot solver) =>
        PointSetTable.EffectiveValue(solver, "breakStretch") is { ValueKind: JsonValueKind.Number } stretch && stretch.GetDouble() > 0;

    // The Constraint cards that run: an empty one does nothing.
    private static IEnumerable<GraphNodeSnapshot> SolvedConstraints(GraphNodeSnapshot system) =>
        ParticleConnect.Constraints(system).Where(card => card.ChildGraph is { Nodes.Count: > 0 });

    /// <summary>The Constraints of the system that link with ◆ <paramref name="topology"/> and can break its links
    /// (TopologyLayer.ParticleRoute.Tear).</summary>
    internal static uint ConstraintTears(GraphNodeSnapshot system, string topology) =>
        SolvedConstraints(system).Select((card, index) => ParticleConnect.Links(card).Contains(topology, StringComparer.Ordinal) &&
            Breaks(ParticleConnect.Solver(card)!) ? 1u << Math.Min(index, 31) : 0u).Aggregate(0u, (all, bit) => all | bit);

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
    // The most merged branches one link topology may have (Core ConstraintSolver::read).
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
                    foreach (var id in ParticleConnect.LinkParameters)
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
                throw new InvalidDataException($"CPU particle '{node.Name}' has a Constraint Solver (links ◆ {topology}). That is not supported inside a Spawnable Group yet; place the particle directly in the effect.");
            RejectSpawnedConstraints(root, child, spawned || node.Kind == GraphNodeKind.SpawnableGroup);
        }
    }

    private static string? SolverTopology(GraphSnapshot graph) => graph.Nodes.Select(node =>
        IsConstraintSolver(node) ? ParameterText(node, "stretchTopology", "").Trim() is { Length: > 0 } name ? name : null
            : node.ChildGraph is { } child ? SolverTopology(child) : null).FirstOrDefault(name => name is not null);

    private readonly record struct ConstraintSetup(string Stretch, string Bend, string Tether, int Iterations, int Substeps,
        double Compliance, double BendCompliance, double Damping, double BreakStretch, double CollideRadius, double CollideFriction, double TetherLength);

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
            throw new InvalidDataException("Constraint Solver needs its links: pick a ◆ topology of this particle under Stretch links. Build one in a Topology card above it, for example Source → Chain → Topology Output.");
        var bend = ParameterText(solver, "bendTopology", "").Trim();
        if (bend == stretch) throw new InvalidDataException($"Constraint Solver: ◆ {stretch} is picked as both Stretch and Bend links. Pick a different topology for Bend, or none.");
        var tether = ParameterText(solver, "tetherTopology", "").Trim();
        if (tether.Length > 0 && (tether == stretch || tether == bend))
            throw new InvalidDataException($"Constraint Solver: ◆ {tether} is picked as Tether links and as {(tether == stretch ? "Stretch" : "Bend")} links. Pick a different topology for Tether, or none.");
        var tetherLength = Real("tetherLength", "Tether Length");
        if (tetherLength == 0) throw new InvalidDataException("Constraint Solver Tether Length must be above 0.");
        var damping = Real("damping", "Damping");
        if (damping > 1) throw new InvalidDataException("Constraint Solver Damping must be from 0 to 1.");
        var breakStretch = Real("breakStretch", "Break Stretch");
        if (breakStretch is > 0 and <= 1)
            throw new InvalidDataException("Constraint Solver Break Stretch is 0 (never break) or above 1 (the stretch ratio that breaks a link).");
        var friction = Real("collideFriction", "Collide friction");
        if (friction > 1) throw new InvalidDataException("Constraint Solver Collide friction must be from 0 to 1.");
        return new(stretch, bend, tether,
            Whole("iterations", 1, MaximumConstraintIterations, "Iterations"), Whole("substeps", 1, MaximumConstraintSubsteps, "Substeps"),
            Real("compliance", "Compliance"), Real("bendCompliance", "Bend Compliance"), damping, breakStretch,
            Real("collideRadius", "Collide radius"), friction, tetherLength);
    }

    // One Constraint of the package: its solver, its shapes, and the ◆ of the Topology cards that run just before it.
    private sealed record PlannedConstraint(ConstraintSetup Setup, IReadOnlyList<GraphNodeSnapshot> Shapes, string ShapeOwner, IReadOnlyList<string> Before);

    /// <summary>The Constraints of a GPU particle from top to bottom, as its program takes them, each with the ◆ that are built just
    /// before it (GpuConstraintLinks): the same cards, rules and errors as a CPU particle's.</summary>
    internal static IReadOnlyList<(LiberaFx.Converter.Gpu.GpuConstraintSettings Settings, IReadOnlyList<string> Before)> GpuConstraints(GraphNodeSnapshot system)
    {
        // #461 the matrix of a shape is an input of the CPU solver only.
        foreach (var card in ParticleConnect.Constraints(system))
            if (card.ChildGraph is { } layer && layer.Nodes.FirstOrDefault(node => IsConstraintShape(node) &&
                    layer.Connections.Any(edge => edge.TargetNodeId == node.Id && edge.TargetPortId == ConstraintMatrixLowering.Port)) is { } moved)
                throw new InvalidDataException($"'{moved.Name}' in the Connect of '{system.Name}': its Matrix pin does nothing on a GPU particle. CPU particles and Point Sets can move a shape. Remove the wire, or use a CPU particle.");
        return PlanConstraints(system).Select(item => (new LiberaFx.Converter.Gpu.GpuConstraintSettings
        {
            StretchTopology = item.Setup.Stretch, BendTopology = item.Setup.Bend, TetherTopology = item.Setup.Tether, Iterations = item.Setup.Iterations, Substeps = item.Setup.Substeps,
            Compliance = item.Setup.Compliance, BendCompliance = item.Setup.BendCompliance, Damping = item.Setup.Damping,
            BreakStretch = item.Setup.BreakStretch, CollideRadius = item.Setup.CollideRadius, CollideFriction = item.Setup.CollideFriction, TetherLength = item.Setup.TetherLength,
            Shapes = PointSetConstraintCompilation.ShapeSettings(item.Shapes, item.ShapeOwner)
        }, item.Before)).ToArray();
    }

    /// <summary>
    /// The particle's Constraints from top to bottom (#469). A ◆ is built at the place of its card, and only when that Constraint
    /// or one below it links with it: a ribbon applies the rule itself, at the final places.
    /// </summary>
    private static IReadOnlyList<PlannedConstraint> PlanConstraints(GraphNodeSnapshot system)
    {
        var solved = SolvedConstraints(system).ToArray();
        var linked = solved.SelectMany(ParticleConnect.Links).ToHashSet(StringComparer.Ordinal);
        var plan = new List<PlannedConstraint>();
        var before = new List<string>();
        foreach (var card in ParticleConnect.Cards(system))
        {
            if (card.Kind == GraphLayers.ParticleTopologyKind) before.AddRange(ParticleConnect.Names(card).Where(linked.Contains));
            else if (solved.Contains(card))
            {
                plan.Add(PlanConstraint(system, card, before));
                before = [];
            }
        }
        return plan;
    }

    private static PlannedConstraint PlanConstraint(GraphNodeSnapshot system, GraphNodeSnapshot card, IReadOnlyList<string> before)
    {
        var layer = card.ChildGraph!;
        var where = $"'{card.Name}' in the Connect of '{system.Name}'";
        var solvers = layer.Nodes.Where(IsConstraintSolver).ToArray();
        if (solvers.Length > 1)
            throw new InvalidDataException($"{where} has one Constraint Solver. Move the others to Constraint cards of their own, or remove them.");
        if (solvers.Length == 0)
            throw new InvalidDataException($"{where} has no Constraint Solver. Add one below '{layer.Nodes[0].Name}', or remove the card.");
        var solver = solvers[0];
        var (problem, topology) = ParticleConnect.Check(system, card);
        if (problem != ParticleConnect.Problem.None && problem != ParticleConnect.Problem.NotChosen)
            throw new InvalidDataException(problem switch
            {
                ParticleConnect.Problem.NoTopology => $"{where} needs links. Put a Topology above it.",
                ParticleConnect.Problem.Below => $"{where}: ◆ {topology} is below. A Constraint uses only the Topologies above it. Move the Topology up.",
                ParticleConnect.Problem.NotHere => $"{where}: ◆ {topology} is not in this Connect. Make it in a Topology card above.",
                _ => $"{where}: ◆ {topology} uses a Trail or a Radial, which join no particle pairs. Use Chain, Spatial, Shortest Path, Propagation, Sequential or Custom Topology."
            });
        var setup = ConstraintSettings(solver);
        var nodes = layer.Nodes.ToDictionary(node => node.Id);
        var shapes = new List<GraphNodeSnapshot>();
        for (var below = solver.Id; layer.Connections.FirstOrDefault(edge => edge.TargetNodeId == below) is { } edge &&
             nodes.TryGetValue(edge.SourceNodeId, out var above) && IsConstraintShape(above) && !shapes.Contains(above); below = above.Id)
            shapes.Insert(0, above);
        if (layer.Nodes.FirstOrDefault(node => IsConstraintShape(node) && !shapes.Contains(node)) is { } loose)
            throw new InvalidDataException($"Connect '{loose.Name}' in {where}: the cards run from shape to shape down to the Constraint Solver.");
        var owner = $"the Constraint Solver of '{system.Name}'";
        PointSetConstraintCompilation.ReadShapes(shapes, owner); // checks them
        return new(setup, shapes, owner, before);
    }

    // Core ConstraintSolver::read: u32 the bytes of the record (0: no Constraint), then the record.
    private static void WriteConstraints(BinaryWriter package, IReadOnlyList<PlannedConstraint> constraints, bool restScales, Guid system,
        PointSetTable table, HashSet<string> used)
    {
        using var record = new MemoryStream();
        using var writer = new BinaryWriter(record);
        if (constraints.Count > 0)
        {
            writer.Write((byte)(restScales ? 1 : 0));
            writer.Write((uint)constraints.Count);
        }
        foreach (var constraint in constraints)
        {
            var setup = constraint.Setup;
            var stretch = ConstraintSource(setup.Stretch, "Stretch", system, table, used);
            var bend = setup.Bend.Length == 0 ? (First: -1, Count: 0) : ConstraintSource(setup.Bend, "Bend", system, table, used);
            var tether = setup.Tether.Length == 0 ? (First: -1, Count: 0) : ConstraintSource(setup.Tether, "Tether", system, table, used);
            var topologies = constraint.Before.Select(name => ConstraintSource(name, "", system, table, used)).ToArray();
            writer.Write((uint)stretch.First);
            writer.Write((uint)stretch.Count);
            writer.Write(unchecked((uint)bend.First));
            writer.Write((uint)bend.Count);
            writer.Write(unchecked((uint)tether.First));
            writer.Write((uint)tether.Count);
            writer.Write((uint)setup.Iterations);
            writer.Write((uint)setup.Substeps);
            foreach (var value in new[] { setup.Compliance, setup.BendCompliance, setup.Damping, setup.BreakStretch, setup.CollideRadius, setup.CollideFriction, setup.TetherLength })
                writer.Write(value);
            writer.Write((uint)topologies.Sum(item => item.Count));
            foreach (var (first, count) in topologies)
                for (var set = 0; set < count; set++) writer.Write((uint)(first + set));
            PointSetConstraintCompilation.WriteShapes(writer, PointSetConstraintCompilation.ReadShapes(constraint.Shapes, constraint.ShapeOwner));
        }
        writer.Flush();
        package.Write((uint)record.Length);
        package.Write(record.ToArray());
    }

    // The table index of the first hidden set that builds ◆ topology and their count (one a merged branch), each checked
    // to be a rule with point pairs over this system.
    private static (int First, int Count) ConstraintSource(string topology, string role, Guid system, PointSetTable table, HashSet<string> used)
    {
        var first = table.IndexOf(ConstraintPointSetName(topology, 0));
        if (first < 0)
            throw new InvalidDataException($"Constraint Solver {role} links: there is no topology ◆ {topology}. Pick one from a Topology card above it.");
        var count = 0;
        while (first + count < table.Sets.Count && table.Sets[first + count].Name == ConstraintPointSetName(topology, count))
        {
            var set = table.Sets[first + count];
            if (set.TopologyRoute is not { } route) throw new InvalidDataException($"Constraint Solver {role} links: ◆ {topology} is not built.");
            if (route.System != system || route.Gpu)
                throw new InvalidDataException($"Constraint Solver {role} links: ◆ {topology} joins other points. Pick a topology whose Source is this particle.");
            if (route.Rule is "trail" or "radial")
                throw new InvalidDataException($"Constraint Solver {role} links: ◆ {topology} uses a {(route.Rule == "trail" ? "Trail" : "Radial")}, which joins no particle pairs. Use Chain, Point Order, Surface Edges, Spatial, Shortest Path, Propagation, Sequential or Custom Topology.");
            used.Add(set.Name);
            count++;
        }
        return (first, count);
    }

    /// <summary>
    /// Places the Constraints' five channels after <paramref name="customCount"/> when the particle has a Constraint, and turns the
    /// InvMass, RestScale and Tension pins into custom reads and writes. The runtime finds the channels at customCount − 5;
    /// RestScale, only when a stage uses it (<paramref name="restScales"/>), is the channel before them.
    /// </summary>
    private static GraphSnapshot[] AssignConstraintSlots(GraphSnapshot[] stages, ref int customCount, bool constrained, out bool restScales)
    {
        restScales = false;
        if (!constrained) return stages;
        restScales = stages.Any(stage => stage.Nodes.Any(IsRestScalePlaceholder));
        var first = customCount + (restScales ? 1 : 0);
        customCount = first + ConstraintChannels;
        return stages.Select(stage => ExpandConstraints(stage, first)).ToArray();
    }

    private static GraphSnapshot ExpandConstraints(GraphSnapshot graph, int first)
    {
        if (!graph.Nodes.Any(IsConstraintPlaceholder)) return graph;
        var invMass = JsonSerializer.SerializeToElement(first + ConstraintInvMassChannel);
        var restScale = JsonSerializer.SerializeToElement(first - 1);
        var tension = JsonSerializer.SerializeToElement(first + ConstraintTensionChannel);
        var read = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleCustomRead"))!;
        var write = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleCustomWrite"))!;
        // Same node ids: the placeholders' edges (signal, value, then) keep working.
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value switch
            {
                InvMassReadKind or RestScaleReadKind or TensionReadKind => new GraphNodeSnapshot(node.Id, read.Kind, read.Name, node.X, node.Y, read.PortType, read.PortCategory,
                    Parameters: [new NodeParameterSnapshot("slot", "int", node.Kind.Value switch { TensionReadKind => tension, RestScaleReadKind => restScale, _ => invMass })]),
                InvMassWriteKind or RestScaleWriteKind => new GraphNodeSnapshot(node.Id, write.Kind, write.Name, node.X, node.Y, write.PortType, write.PortCategory,
                    Parameters: [new NodeParameterSnapshot("slot", "int", node.Kind.Value == RestScaleWriteKind ? restScale : invMass)]),
                _ => node
            }).ToArray()
        };
    }
}
