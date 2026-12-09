using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Compilation;

// Constraint System stage 1 (#108, docs/design/constraints.md). The Constraint Solver node lowers to the
// runtime op CpuParticleConstraintRuntime (0xC1) in the Update program; its parameters travel as three
// Vector4 constants, so the CPU particle package format is unchanged. The solver's per-particle state takes
// twelve custom channels after every other channel (the user's, the Location's and the goals'):
// PrevPosition 3, InvMass 1, then the rest length of each of the eight links.
public static partial class CpuParticleCompilation
{
    internal const string ConstraintSolverKind = "CpuParticleConstraintSolver";
    internal const string ConstraintRuntimeKind = "CpuParticleConstraintRuntime";
    // Compile-time placeholders for the InvMass pins (no node definition); AssignConstraintSlots replaces them.
    internal const string InvMassReadKind = "CpuParticleInvMassRead";
    internal const string InvMassWriteKind = "CpuParticleInvMassWrite";
    internal const int ConstraintChannels = 12;
    internal const int ConstraintInvMassChannel = 3;
    internal const int MaximumConstraintIterations = 32, MaximumConstraintSubsteps = 8;

    internal static GraphNodeSnapshot InvMassPlaceholder(bool write, Guid id, GraphNodeSnapshot near) =>
        new(id, new GraphNodeKind(write ? InvMassWriteKind : InvMassReadKind), write ? "InvMass write" : "InvMass read", near.X, near.Y,
            write ? "Signal" : "Float", write ? GraphPortCategory.Signal : GraphPortCategory.Parameter);

    private static bool IsConstraintSolver(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) == ConstraintSolverKind;
    private static bool IsInvMassPlaceholder(GraphNodeSnapshot node) => node.Kind.Value is InvMassReadKind or InvMassWriteKind;

    private static bool UsesInvMass(GraphSnapshot stage) => stage.Nodes.Any(node => CpuParticleSchema.Name(node.Kind) switch
    {
        "CpuParticleAttributesInput" => stage.Connections.Any(edge => edge.SourceNodeId == node.Id && edge.SourcePortId == "invMass"),
        "CpuParticleAttributesOutput" => HasInput(stage, node, "invMass"),
        _ => false
    });

    /// <summary>
    /// Checks the Constraint Solver placement and parameters on the flattened Spawn and Update graphs:
    /// Update only, at most one per system, wired into the Update chain, and InvMass only with a solver.
    /// </summary>
    internal static void ValidateConstraints(GraphSnapshot spawn, GraphSnapshot update)
    {
        if (spawn.Nodes.Any(IsConstraintSolver))
            throw new InvalidDataException("Constraint Solver runs in Update only. Move it to the end of the Update stage's chain.");
        var solvers = update.Nodes.Where(IsConstraintSolver).ToArray();
        if (solvers.Length > 1)
            throw new InvalidDataException("A CPU particle system has one Constraint Solver. Remove the extra ones from Update.");
        if (solvers.Length == 0)
        {
            if (UsesInvMass(spawn) || UsesInvMass(update))
                throw new InvalidDataException("InvMass is read by the Constraint Solver. Add a Constraint Solver at the end of the Update chain, or disconnect InvMass.");
            return;
        }
        var solver = solvers[0];
        if (!HasInput(update, solver, "signal"))
            throw new InvalidDataException("Connect the Constraint Solver into the Update chain: wire Then of the last Update node (usually Particle Stage Output) to Solve.");
        _ = ConstraintSettings(solver);
    }

    private readonly record struct ConstraintSetup(int Pattern, int Size, bool Bend, int Iterations, int Substeps,
        double Compliance, double BendCompliance, double Damping, double BreakStretch);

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
        double Real(string id, string label)
        {
            var value = Parameter(solver, id);
            var number = value.ValueKind == JsonValueKind.Number ? value.GetDouble() : double.NaN;
            if (!double.IsFinite(number) || number < 0)
                throw new InvalidDataException($"Constraint Solver {label} must be 0 or more.");
            return number;
        }
        var pattern = Whole("pattern", 0, 1, "Pattern");
        var size = pattern == 0 ? Whole("strand", 2, 1_000_000, "Strand (particles per strand)")
            : Whole("width", 2, 1_000_000, "Width (particles per row)");
        var bendValue = Parameter(solver, "bend");
        var bend = bendValue.ValueKind == JsonValueKind.True;
        var damping = Real("damping", "Damping");
        if (damping > 1) throw new InvalidDataException("Constraint Solver Damping must be from 0 to 1.");
        var breakStretch = Real("breakStretch", "Break Stretch");
        if (breakStretch is > 0 and <= 1)
            throw new InvalidDataException("Constraint Solver Break Stretch is 0 (never break) or above 1 (the stretch ratio that breaks a link).");
        return new(pattern, size, bend,
            Whole("iterations", 1, MaximumConstraintIterations, "Iterations"), Whole("substeps", 1, MaximumConstraintSubsteps, "Substeps"),
            Real("compliance", "Compliance"), Real("bendCompliance", "Bend Compliance"), damping, breakStretch);
    }

    /// <summary>
    /// Places the solver's twelve channels after <paramref name="customCount"/> when Update holds a Constraint
    /// Solver, lowers it to the runtime op and turns the InvMass pins into custom reads and writes.
    /// The runtime finds the channels at customCount − 12 and checks the op's base against it.
    /// </summary>
    private static GraphSnapshot[] AssignConstraintSlots(GraphSnapshot[] stages, ref int customCount)
    {
        if (!stages.Any(stage => stage.Nodes.Any(IsConstraintSolver))) return stages;
        var first = customCount;
        customCount += ConstraintChannels;
        return stages.Select(stage => ExpandConstraints(stage, first)).ToArray();
    }

    private static GraphSnapshot ExpandConstraints(GraphSnapshot graph, int first)
    {
        if (!graph.Nodes.Any(node => IsConstraintSolver(node) || IsInvMassPlaceholder(node))) return graph;
        var invMass = JsonSerializer.SerializeToElement(first + ConstraintInvMassChannel);
        var read = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleCustomRead"))!;
        var write = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticleCustomWrite"))!;
        var runtime = GraphNodeDefinition.Find(new GraphNodeKind(ConstraintRuntimeKind))!;
        // Same node ids: the placeholders' and the solver's edges (signal, value, then) keep working.
        return graph with
        {
            Nodes = graph.Nodes.Select(node =>
            {
                if (node.Kind.Value == InvMassReadKind)
                    return new GraphNodeSnapshot(node.Id, read.Kind, read.Name, node.X, node.Y, read.PortType, read.PortCategory,
                        Parameters: [new NodeParameterSnapshot("slot", "int", invMass)]);
                if (node.Kind.Value == InvMassWriteKind)
                    return new GraphNodeSnapshot(node.Id, write.Kind, write.Name, node.X, node.Y, write.PortType, write.PortCategory,
                        Parameters: [new NodeParameterSnapshot("slot", "int", invMass)]);
                if (!IsConstraintSolver(node)) return node;
                var setup = ConstraintSettings(node);
                NodeParameterSnapshot Vector(string id, params double[] lanes) => new(id, "vector4", JsonSerializer.SerializeToElement(lanes));
                return new GraphNodeSnapshot(node.Id, runtime.Kind, runtime.Name, node.X, node.Y, runtime.PortType, runtime.PortCategory,
                    Parameters:
                    [
                        Vector("layout", setup.Pattern, setup.Size, setup.Bend ? 1 : 0, first),
                        Vector("solve", setup.Iterations, setup.Substeps, setup.Compliance, setup.BendCompliance),
                        Vector("response", setup.Damping, setup.BreakStretch, 0, 0)
                    ]);
            }).ToArray()
        };
    }
}
