using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

// Field kinds (docs/design/field-kinds.md): Composite, Procedural, Derived and Simulation Fields.
public enum WorldFieldCompositeOperation : byte { Add = 0, Multiply = 1, Blend = 2, Max = 3, Min = 4, Carry = 5 }
// The answer of a Field that masks (Multiply, B) or weighs (Blend, Weight).
public enum WorldFieldCompositeBy : byte { Influence = 0, Density = 1, Temperature = 2 }
public enum WorldFieldPattern : byte { Noise = 0, Gradient = 1, Radial = 2 }
public enum WorldFieldSolver : byte { Velocity = 0, Fluid = 1, Baked = 2 }

// One reading: result = Operation(result, Field B), Blend at what Weight answers (or Blend when Weight is -1). Carry (a Carry
// Field, #455): the readings before it are taken where the velocity of B has carried them from; Blend is its seconds.
public readonly record struct WorldFieldCompositeStep(WorldFieldCompositeOperation Operation, int B, int Weight, double Blend,
    WorldFieldCompositeBy By = WorldFieldCompositeBy.Influence)
{
    /// <summary>Blend, when a node gives it.</summary>
    public WorldFieldLiveNumber? Live { get; init; }
}

// First, then up to 8 readings; chains through input A (the Field of a Carry) are flattened, so First, B and Weight are never
// Composite. At most one is a Carry, as everything before it is read twice.
public sealed record WorldFieldComposite(int First, IReadOnlyList<WorldFieldCompositeStep> Steps);

public sealed record WorldFieldProcedural(WorldFieldPattern Pattern, double Frequency, int Octaves, double Speed, uint Seed,
    (double X, double Y, double Z) End, double Falloff);

// Source: the Field whose force drives the grid, or -1.
public sealed record WorldFieldSimulation(WorldFieldSolver Solver, double Cell, double Decay, double Diffusion, int Source)
{
    /// <summary>Baked solver: the LFBK Field Sequence it plays (docs/design/bake.md).</summary>
    public byte[]? Baked { get; init; }
}

public sealed partial record WorldFieldTable
{
    public const string CompositeKind = "WorldFieldComposite";
    /// <summary>The pins for more than two Fields of a Composite Field: more0 (C), more1 (D) …</summary>
    public const string CompositeMore = "more";
    /// <summary>#455 (docs/design/fluid-fields.md): a Field moved by the velocity of another. A row of the kind Composite.</summary>
    public const string CarryKind = "WorldFieldCarry";
    public const double MaxCarrySeconds = 60;
    public const string ProceduralKind = "WorldFieldProcedural";
    public const string DerivedKind = "WorldFieldDerived";
    /// <summary>#350 (docs/design/line-velocity-field.md): the velocity of the nearest place on a topology's lines. Lowers like a
    /// Derived Field from a topology.</summary>
    public const string LineVelocityKind = "WorldFieldLineVelocity";
    public const string SimulationKind = "WorldFieldSimulation";
    public const int MaxCompositeSteps = 8;
    public const int MaxSimulationCells = 32768;
    public const int MaxFluids = 8; // world_field::kMaxFluidsPerField

    public static bool IsFieldKind(string kind) => kind is "WorldFieldCollectParticles" or "WorldFieldPublishAttractor" or
        "WorldFieldCollectFields" or "WorldFieldSceneDepth" or "WorldFieldCollectExternal" or "WorldFieldCollectFluids" or CompositeKind or CarryKind or ProceduralKind or
        DerivedKind or LineVelocityKind or SimulationKind or SdfKind or GatherKind;

    /// <summary>The nodes that read this effect's own lines through an internal tag.</summary>
    public static bool ReadsLines(string kind) => kind is DerivedKind or LineVelocityKind;

    /// <summary>What such a node reads: 0 a particle system's ribbon, 1 a topology, 2 a curve Point Set.</summary>
    public static int LineSource(GraphNodeSnapshot node) => node.Kind.Value == LineVelocityKind ? 1 : (int)Number(node, "source", 0);

    // A Derived Field's internal tag: the k-th Derived Field node of the Field graph. Under LiberaTag.InternalRoot,
    // which authors cannot type, so only the Field itself (self-only) collects it.
    public static string DerivedTag(int k) => $"{LiberaTag.InternalRoot}.derived.d{k}";
    public static string DerivedPointSetName(string field) => $"{LiberaTag.InternalRoot}.derived.{field}";

    // The hidden Topology Points sets that Fields from a topology need, in the order Extract numbers them. The lines of a
    // topology whose velocity is read (#350) are built once, for every such Field of that topology.
    public static IReadOnlyList<(string Name, string Topology, IReadOnlyList<string> Tags, bool Velocities)> DerivedTopologies(GraphSnapshot root,
        IReadOnlyDictionary<Guid, int>? numbers = null)
    {
        var fields = new List<(string Name, string Topology, string Tag, bool Velocity)>();
        foreach (var (node, index) in DerivedNodes(root, numbers))
        {
            if (LineSource(node) != 1) continue;
            var topology = Text(node, "topology").Trim();
            if (topology.Length == 0) continue; // Extract reports it
            fields.Add((DerivedPointSetName(Text(node, "fieldName").Trim()), topology, DerivedTag(index), node.Kind.Value == LineVelocityKind));
        }
        var moving = fields.Where(field => field.Velocity).Select(field => field.Topology).ToHashSet(StringComparer.Ordinal);
        return fields.GroupBy(field => moving.Contains(field.Topology) ? (field.Topology, "") : (field.Topology, field.Tag))
            .Select(group => (group.First().Name, group.First().Topology,
                (IReadOnlyList<string>)[.. group.Select(field => field.Tag)], moving.Contains(group.First().Topology))).ToArray();
    }

    // Curve Fields (#105): the curve Point Set each one reads and the internal tag Extract gives it.
    public static IReadOnlyList<(string PointSet, string Tag)> DerivedCurves(GraphSnapshot root,
        IReadOnlyDictionary<Guid, int>? numbers = null)
    {
        var curves = new List<(string, string)>();
        foreach (var (node, index) in DerivedNodes(root, numbers))
        {
            if (LineSource(node) != 2) continue;
            var pointSet = Text(node, "pointSet").Trim();
            if (pointSet.Length > 0) curves.Add((pointSet, DerivedTag(index)));
        }
        return curves;
    }

    private static WorldFieldDefinition ReadKind(GraphNodeSnapshot node, string name, int derivedIndex)
    {
        var strength = Number(node, "strength", 1);
        if (!double.IsFinite(strength)) throw new InvalidDataException($"Field '{name}' Strength must be finite.");
        var offset = Vector(node, "offset");
        switch (node.Kind.Value)
        {
            case CompositeKind:
            {
                var operation = Choice(node, "operation", 4, name, "Operation must be 0 (add), 1 (multiply), 2 (blend), 3 (max) or 4 (min)");
                var blend = Number(node, "blend", 0.5);
                if (!(blend >= 0 && blend <= 1)) throw new InvalidDataException($"Field '{name}' Blend must be 0 to 1.");
                // The wires are resolved once every row exists (ResolveWires); B = -2 marks "not yet".
                return Row(name, WorldFieldKind.Composite, 1, strength, offset) with
                {
                    Composite = new WorldFieldComposite(-2, [new WorldFieldCompositeStep((WorldFieldCompositeOperation)operation, -2, -1, blend,
                        (WorldFieldCompositeBy)Choice(node, "by", 2, name, "By must be 0 (influence), 1 (density) or 2 (temperature)")) { Live = Wired(node).FirstOrDefault() }])
                };
            }
            case CarryKind:
            {
                var seconds = Number(node, "seconds", 0.25);
                if (!(seconds >= 1e-3 && seconds <= MaxCarrySeconds))
                    throw new InvalidDataException($"Carry Field '{name}' Seconds must be 0.001 to {MaxCarrySeconds}.");
                return Row(name, WorldFieldKind.Composite, 1, strength, offset) with
                {
                    Composite = new WorldFieldComposite(-2, [new WorldFieldCompositeStep(WorldFieldCompositeOperation.Carry, -2, -1, seconds) { Live = Wired(node).FirstOrDefault() }])
                };
            }
            case ProceduralKind:
            {
                var pattern = Choice(node, "mode", 2, name, "Pattern must be 0 (noise), 1 (gradient) or 2 (radial)");
                var frequency = Number(node, "frequency", 0.5);
                if (!(frequency >= 1e-6 && frequency <= 1000)) throw new InvalidDataException($"Field '{name}' Frequency must be more than 0 and at most 1000 a metre.");
                var octaves = Number(node, "octaves", 2);
                if (octaves is < 1 or > 8 || Math.Truncate(octaves) != octaves) throw new InvalidDataException($"Field '{name}' Octaves must be a whole number from 1 to 8.");
                var speed = Number(node, "speed", 0.2);
                if (!double.IsFinite(speed) || Math.Abs(speed) > 1e6) throw new InvalidDataException($"Field '{name}' Flow speed must be -1000000 to 1000000.");
                var seed = Number(node, "seed", 0);
                if (seed is < 0 or > uint.MaxValue || Math.Truncate(seed) != seed) throw new InvalidDataException($"Field '{name}' Seed must be a whole number from 0 to 4294967295.");
                var end = Vector(node, "end", (0, 1, 0));
                if (pattern == 1 && end is (0, 0, 0)) throw new InvalidDataException($"Field '{name}' End must not be zero.");
                if (Math.Max(Math.Abs(end.Item1), Math.Max(Math.Abs(end.Item2), Math.Abs(end.Item3))) > 1e6)
                    throw new InvalidDataException($"Field '{name}' End must be within 1000000 metres.");
                var radius = Number(node, "radius", 5);
                if (!(radius > 0) || !double.IsFinite(radius)) throw new InvalidDataException($"Field '{name}' Radius must be positive.");
                var falloff = Number(node, "falloff", 1);
                if (!(falloff >= 1e-3 && falloff <= 64)) throw new InvalidDataException($"Field '{name}' Falloff must be 0.001 to 64.");
                return Row(name, WorldFieldKind.Procedural, radius, strength, offset) with
                {
                    Procedural = new WorldFieldProcedural((WorldFieldPattern)pattern, frequency, (int)octaves, speed, (uint)seed, end, falloff)
                };
            }
            case DerivedKind:
            {
                var source = Choice(node, "source", 2, name, "From must be 0 (a ribbon of particles), 1 (a topology) or 2 (a curve Point Set)");
                var radius = Number(node, "radius", 1);
                if (!(radius > 0) || !double.IsFinite(radius)) throw new InvalidDataException($"Field '{name}' Radius must be positive.");
                var target = Text(node, source switch { 0 => "system", 1 => "topology", _ => "pointSet" }).Trim();
                if (target.Length == 0)
                    throw new InvalidDataException(source switch
                    {
                        0 => $"Derived Field '{name}': choose the CPU particle system its ribbon follows.",
                        1 => $"Derived Field '{name}': choose the topology whose lines it reads.",
                        _ => $"Derived Field '{name}': choose the curve Point Set it follows."
                    });
                var flow = source == 2 ? Number(node, "flow", 0) : 0;
                var swirl = source == 2 ? Number(node, "swirl", 0) : 0;
                if (!(Math.Abs(flow) <= 1e6) || !(Math.Abs(swirl) <= 1e6))
                    throw new InvalidDataException($"Field '{name}' Flow and Swirl must be -1000000 to 1000000.");
                return new WorldFieldDefinition(name, WorldFieldKind.CollectParticles, LiberaTagQueryMode.Any, [], [DerivedTag(derivedIndex)],
                    radius, strength, false, 4096, (0, 0, 0), WorldFieldShape.Ribbon)
                {
                    SelfOnly = true, DerivedSystem = source == 0 ? target : null, DerivedTopology = source == 1 ? target : null,
                    DerivedPointSet = source == 2 ? target : null, Flow = flow, Swirl = swirl
                };
            }
            case LineVelocityKind:
            {
                var radius = Number(node, "radius", 1);
                if (!(radius > 0) || !double.IsFinite(radius)) throw new InvalidDataException($"Field '{name}' Radius must be positive.");
                var topology = Text(node, "topology").Trim();
                if (topology.Length == 0) throw new InvalidDataException($"Line Velocity Field '{name}': choose the topology whose lines it reads.");
                return new WorldFieldDefinition(name, WorldFieldKind.CollectParticles, LiberaTagQueryMode.Any, [], [DerivedTag(derivedIndex)],
                    radius, strength, false, 4096, (0, 0, 0), WorldFieldShape.Ribbon)
                {
                    SelfOnly = true, DerivedTopology = topology, LineVelocity = true
                };
            }
            case SdfKind:
                return ReadSdf(node, name, strength, offset);
            case GatherKind:
                return ReadGather(node, name, strength, offset);
            default:
            {
                var solver = Choice(node, "solver", 1, name, "Solver must be 0 (velocity) or 1 (fluid)");
                if (Bool(node, "playBaked", false))
                {
                    var baked = BakedFieldSequence(node, name);
                    return Row(name, WorldFieldKind.Simulation, 1, strength, offset) with
                    {
                        Extent = (baked.Header.BoxSize[0] / 2, baked.Header.BoxSize[1] / 2, baked.Header.BoxSize[2] / 2),
                        Simulation = new WorldFieldSimulation(WorldFieldSolver.Baked, baked.Header.BoxSize[0] / baked.Header.Dims[0], 0, 0, -1)
                        {
                            Baked = baked.Bytes
                        }
                    };
                }
                var extent = Vector(node, "extent", (4, 4, 4));
                if (!(extent.Item1 > 0 && extent.Item2 > 0 && extent.Item3 > 0) || Math.Max(extent.Item1, Math.Max(extent.Item2, extent.Item3)) > 1e6)
                    throw new InvalidDataException($"Field '{name}' Half size must be more than 0 and at most 1000000.");
                var cell = Number(node, "cell", 0.5);
                if (!(cell >= 1e-3 && cell <= 1000)) throw new InvalidDataException($"Field '{name}' Cell size must be 0.001 to 1000 metres.");
                double Count(double half) => Math.Max(1, Math.Ceiling(2 * half / cell));
                var cells = Count(extent.Item1) * Count(extent.Item2) * Count(extent.Item3);
                if (Math.Max(Count(extent.Item1), Math.Max(Count(extent.Item2), Count(extent.Item3))) > 64 || cells > MaxSimulationCells)
                    throw new InvalidDataException($"Simulation Field '{name}' would have {cells:0} cells; at most 64 along an axis and {MaxSimulationCells} in all. Make the cells larger or the box smaller." + LimitRegistry.Cite("field-grid-cells"));
                var decay = Number(node, "decay", 1);
                if (!(decay >= 0 && decay <= 1e6)) throw new InvalidDataException($"Field '{name}' Decay must be 0 to 1000000 seconds.");
                var diffusion = Number(node, "diffusion", 0.1);
                if (!(diffusion >= 0 && diffusion <= 1)) throw new InvalidDataException($"Field '{name}' Diffusion must be 0 to 1.");
                return Row(name, WorldFieldKind.Simulation, 1, strength, offset) with
                {
                    Extent = extent, Simulation = new WorldFieldSimulation((WorldFieldSolver)solver, cell, decay, diffusion, -1)
                };
            }
        }
    }

    // The node's hidden bakedData (base64 LFBK): a Field Sequence of velocity (+ density), cubic cells, <= 64 a side.
    private static (Services.Bake.BakeFile.Header Header, byte[] Bytes) BakedFieldSequence(GraphNodeSnapshot node, string name)
    {
        var text = node.Parameters?.FirstOrDefault(item => item.Id == "bakedData")?.Value is { ValueKind: JsonValueKind.String } value
            ? value.GetString() : null;
        if (string.IsNullOrEmpty(text))
            throw new InvalidDataException($"Simulation Field '{name}' plays baked data but has none. Bake it first, or turn Play Baked off.");
        byte[] bytes;
        try { bytes = Convert.FromBase64String(text); }
        catch (FormatException) { throw new InvalidDataException($"Simulation Field '{name}' has damaged baked data."); }
        var data = Services.Bake.BakeFile.Read(bytes);
        var h = data.Header;
        var cell = h.BoxSize[0] / h.Dims[0];
        if (h.Kind != Services.Bake.BakeFile.BakeKind.FieldSequence || h.Channels < 3 || h.CellsPerFrame > MaxSimulationCells ||
            h.Dims.Any(axis => axis > 64) || !(cell > 0) ||
            Enumerable.Range(0, 3).Any(k => Math.Abs(h.BoxSize[k] / h.Dims[k] - cell) > cell * 1e-6))
            throw new InvalidDataException($"Simulation Field '{name}': the baked data must be a velocity Field Sequence with cubic cells, at most 64 a side and {MaxSimulationCells} cells." + LimitRegistry.Cite("field-grid-cells"));
        return (h, bytes);
    }

    private static WorldFieldDefinition Row(string name, WorldFieldKind kind, double radius, double strength, (double, double, double) offset) =>
        new(name, kind, LiberaTagQueryMode.Any, [], [], radius, strength, false, 1, offset);

    // Composite inputs (A, B, Weight) and Simulation sources are wires from other Field nodes' outputs.
    private static void ResolveWires(GraphSnapshot graph, List<WorldFieldDefinition> fields, IReadOnlyDictionary<Guid, int> rows)
    {
        var nodes = graph.Nodes.ToDictionary(node => node.Id);
        int? Input(Guid node, string port)
        {
            var edge = graph.Connections.FirstOrDefault(edge => edge.TargetNodeId == node && edge.TargetPortId == port);
            if (edge is null) return null;
            if (!rows.TryGetValue(edge.SourceNodeId, out var row))
                throw new InvalidDataException($"Field '{fields[rows[node]].Name}': its {port} input is wired from '{(nodes.TryGetValue(edge.SourceNodeId, out var source) ? source.Name : "?")}', which is not a Field that can be read here.");
            return row;
        }
        var resolved = new Dictionary<int, WorldFieldComposite>();
        var visiting = new HashSet<int>();
        WorldFieldComposite Resolve(int row)
        {
            if (resolved.TryGetValue(row, out var done)) return done;
            var field = fields[row];
            if (!visiting.Add(row)) throw new InvalidDataException($"Composite Field '{field.Name}' feeds back into itself. Remove the loop.");
            var node = rows.First(pair => pair.Value == row).Key;
            var step = field.Composite!.Steps[0];
            if (step.Operation == WorldFieldCompositeOperation.Carry)
            {
                var moved = Input(node, "source") ?? throw new InvalidDataException($"Carry Field '{field.Name}' needs a Field wired to Field: the one that is carried.");
                var flow = Input(node, "flow") ?? throw new InvalidDataException($"Carry Field '{field.Name}' needs a Field wired to Flow: the one that carries, such as a fluid.");
                if (fields[flow].Kind == WorldFieldKind.Composite)
                    throw new InvalidDataException($"Carry Field '{field.Name}': Flow is the {(IsCarry(fields[flow]) ? "Carry" : "Composite")} Field '{fields[flow].Name}'. Wire a plain Field.");
                if (!HasVelocity(fields[flow]))
                    throw new InvalidDataException($"Carry Field '{field.Name}': the Field '{fields[flow].Name}' wired to Flow has no Velocity, so it carries nothing. Wire a fluid, a Simulation Field, a Particle Field, a Line Velocity Field or Collect Libera Fluids.");
                return Finish(moved, step with { B = flow });
            }
            var a = Input(node, "a") ?? throw new InvalidDataException($"Composite Field '{field.Name}' needs a Field wired to A.");
            var b = Input(node, "b") ?? throw new InvalidDataException($"Composite Field '{field.Name}' needs a Field wired to B.");
            var weight = Input(node, "weight");
            if (weight is not null && step.Operation != WorldFieldCompositeOperation.Blend)
                throw new InvalidDataException($"Composite Field '{field.Name}': Weight is used only by Blend. Disconnect it or choose Blend.");
            if (fields[b].Kind == WorldFieldKind.Composite)
                throw new InvalidDataException($"Composite Field '{field.Name}': B is the {(IsCarry(fields[b]) ? "Carry" : "Composite")} Field '{fields[b].Name}'. Chain Composite and Carry Fields through A.");
            if (weight is { } w && fields[w].Kind == WorldFieldKind.Composite)
                throw new InvalidDataException($"Composite Field '{field.Name}': Weight is the {(IsCarry(fields[w]) ? "Carry" : "Composite")} Field '{fields[w].Name}'. Wire a plain Field.");
            if (a == row || b == row || weight == row) throw new InvalidDataException($"Composite Field '{field.Name}' feeds back into itself. Remove the loop.");
            // The third Field and the next ones (C, D …): one more reading each, in their order. One without a wire adds nothing.
            var steps = new List<WorldFieldCompositeStep> { step with { B = b, Weight = weight ?? -1 } };
            for (var index = 0; index < MaxCompositeSteps; index++)
            {
                if (Input(node, CompositeMore + index) is not { } more) continue;
                if (step.Operation == WorldFieldCompositeOperation.Blend)
                    throw new InvalidDataException($"Composite Field '{field.Name}': Blend mixes two Fields, A and B. Disconnect the others, or choose another Operation.");
                if (more == row) throw new InvalidDataException($"Composite Field '{field.Name}' feeds back into itself. Remove the loop.");
                if (fields[more].Kind == WorldFieldKind.Composite)
                    throw new InvalidDataException($"Composite Field '{field.Name}': {(char)('C' + index)} is the {(IsCarry(fields[more]) ? "Carry" : "Composite")} Field '{fields[more].Name}'. Chain Composite and Carry Fields through A.");
                steps.Add(step with { B = more });
            }
            return Finish(a, [.. steps]);

            // The readings of the chain behind `chain`, then these.
            WorldFieldComposite Finish(int chain, params WorldFieldCompositeStep[] own)
            {
                if (chain == row) throw new InvalidDataException($"Field '{field.Name}' feeds back into itself. Remove the loop.");
                var inner = fields[chain].Kind == WorldFieldKind.Composite ? Resolve(chain) : new WorldFieldComposite(chain, []);
                var result = new WorldFieldComposite(inner.First, [.. inner.Steps, .. own]);
                if (result.Steps.Count > MaxCompositeSteps)
                    throw new InvalidDataException($"Composite Field '{field.Name}' joins {result.Steps.Count + 1} Fields with its chain; at most {MaxCompositeSteps + 1}." + LimitRegistry.Cite("composite-field-steps"));
                if (result.Steps.Count(item => item.Operation == WorldFieldCompositeOperation.Carry) > 1)
                    throw new InvalidDataException($"Field '{field.Name}': two Carry Fields are in one chain; at most one. Everything before a Carry is read twice.");
                visiting.Remove(row);
                resolved[row] = result;
                return result;
            }
        }
        foreach (var row in rows.Values.Order())
        {
            if (fields[row].Kind == WorldFieldKind.Sdf) fields[row] = ResolveSdfShapes(graph, fields[row], rows.First(pair => pair.Value == row).Key);
            else if (fields[row].Kind == WorldFieldKind.Composite) fields[row] = fields[row] with { Composite = Resolve(row) };
            else if (fields[row].Kind == WorldFieldKind.Simulation)
            {
                var node = rows.First(pair => pair.Value == row).Key;
                var source = Input(node, "source") ?? -1;
                // A field playing baked data keeps its Source wire for going back to live, but reads only the bake.
                if (fields[row].Simulation!.Solver == WorldFieldSolver.Baked) continue;
                if (source >= 0 && (source == row || fields[source].Kind == WorldFieldKind.Simulation))
                    throw new InvalidDataException($"Simulation Field '{fields[row].Name}': its Source is another Simulation Field. Wire a Field that pushes (Primitive, Procedural, Composite…).");
                fields[row] = fields[row] with { Simulation = fields[row].Simulation! with { Source = source } };
            }
        }
    }

    private static bool IsCarry(WorldFieldDefinition field) => field.Composite?.Steps[^1].Operation == WorldFieldCompositeOperation.Carry;

    /// <summary>The kinds that answer a Velocity.</summary>
    private static bool HasVelocity(WorldFieldDefinition field) => field.LineVelocity ||
        field.Kind is WorldFieldKind.CollectExternal or WorldFieldKind.CollectFluids or WorldFieldKind.Simulation or WorldFieldKind.Gather;

    // Per-Field tail (LbCpuParticlePackage.cpp readFieldKind).
    private static void WriteKind(BinaryWriter writer, WorldFieldDefinition field)
    {
        writer.Write(field.LineVelocity ? (byte)2 : field.SelfOnly ? (byte)1 : (byte)0);
        if (field.SelfOnly && !field.LineVelocity)
        {
            writer.Write(field.Flow);
            writer.Write(field.Swirl);
        }
        if (field.Composite is { } composite)
        {
            writer.Write((uint)composite.First);
            writer.Write((uint)composite.Steps.Count);
            foreach (var step in composite.Steps)
            {
                writer.Write((byte)step.Operation);
                writer.Write((byte)step.By);
                writer.Write((uint)step.B);
                writer.Write(step.Weight < 0 ? uint.MaxValue : (uint)step.Weight);
                writer.Write(step.Blend);
            }
        }
        else if (field.Procedural is { } procedural)
        {
            writer.Write((byte)procedural.Pattern);
            writer.Write(procedural.Frequency);
            writer.Write((uint)procedural.Octaves);
            writer.Write(procedural.Speed);
            writer.Write(procedural.Seed);
            writer.Write(procedural.End.X);
            writer.Write(procedural.End.Y);
            writer.Write(procedural.End.Z);
            writer.Write(procedural.Falloff);
        }
        else if (field.Sdf is { } sdf) WriteSdf(writer, sdf);
        else if (field.Gather is { } gather) WriteGather(writer, gather);
        else if (field.Simulation is { } simulation)
        {
            writer.Write((byte)simulation.Solver);
            writer.Write(simulation.Cell);
            writer.Write(simulation.Decay);
            writer.Write(simulation.Diffusion);
            writer.Write(simulation.Source < 0 ? uint.MaxValue : (uint)simulation.Source);
            if (simulation.Solver == WorldFieldSolver.Baked)
            {
                writer.Write((uint)simulation.Baked!.Length);
                writer.Write(simulation.Baked);
            }
        }
    }
}
