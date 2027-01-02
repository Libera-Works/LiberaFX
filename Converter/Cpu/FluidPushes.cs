using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>What the pin "Pushed by" of a fluid is in the package: the index of its Field in the Field table (-1: none), its place
/// among the fluids of the effect (a fluid steps after those that push it), and whether it pushes itself, also through others.
/// FilledBy: the same index for the pin "Filled by" of Fluid 3D (#528, docs/design/fluid-fill.md).</summary>
public sealed record FluidPush(int PushedBy, int StepOrder, bool InLoop, int FilledBy = -1)
{
    public static FluidPush None { get; } = new(-1, 0, false);
}

/// <summary>
/// "Pushed by" of Fluid 2D / 3D (#455, docs/design/fluid-fields.md section 6): one Field whose Force pushes the fluid. A wire
/// counts first; without one, the name in the parameter of the same id does. <see cref="LocalFieldLowering"/> turns the wire
/// into the id of the Field, as the fluid leaves the graph of its Fields.
/// </summary>
public static class FluidPushes
{
    /// <summary>The pin, and the parameter with the name of the Field.</summary>
    public const string Pin = "pushedBy";
    /// <summary>"Filled by" of Fluid 3D: the Field that gives a smoke its shape. It is wired and named as <see cref="Pin"/> is.</summary>
    public const string FillPin = "filledBy";
    public static IReadOnlyList<string> Pins { get; } = [Pin, FillPin];
    // Compile time only: the Field of the wire, and what the Field table says.
    private const string WireParameter = "liberafxFieldWire.", PushParameter = "liberafxFluidPush";
    private const int MostSteps = 256; // kLbFluidSteps

    public static bool IsPin(GraphConnectionSnapshot edge, IReadOnlySet<Guid> fluids) =>
        edge.TargetPortId is Pin or FillPin && fluids.Contains(edge.TargetNodeId);

    /// <summary>The name of the Field at the pin, when no wire is there. Empty for none.</summary>
    public static string Name(GraphNodeSnapshot fluid, string pin) => Wire(fluid, pin) is null ? Text(fluid, pin).Trim() : "";

    internal static Guid? Wire(GraphNodeSnapshot fluid, string pin) => Guid.TryParse(Text(fluid, WireParameter + pin), out var id) ? id : null;

    internal static GraphNodeSnapshot WithWire(GraphNodeSnapshot fluid, string pin, Guid field) => With(fluid, WireParameter + pin, field.ToString("N"));

    /// <summary>What <see cref="Bind"/> found, or null when the graph was not bound to a Field table.</summary>
    public static FluidPush? Read(GraphNodeSnapshot fluid) =>
        Text(fluid, PushParameter) is { Length: > 0 } text ? JsonSerializer.Deserialize<FluidPush>(text) : null;

    /// <summary>Whether a Field pushes or fills the fluid.</summary>
    public static bool ReadsField(GraphNodeSnapshot fluid) => Pins.Any(pin => Wire(fluid, pin) is not null || Name(fluid, pin).Length > 0);

    /// <summary>Gives every fluid its Fields, its place in the order and whether it is in a loop. used: the names of these
    /// Fields.</summary>
    internal static GraphSnapshot Bind(GraphSnapshot effect, WorldFieldTable table, ISet<string> used)
    {
        var pushes = Find(effect, table);
        if (pushes.Count == 0) return effect;
        used.UnionWith(pushes.Values.SelectMany(push => new[] { push.PushedBy, push.FilledBy }).Where(field => field >= 0).Select(field => table.Fields[field].Name));
        return Rewrite(effect);

        GraphSnapshot Rewrite(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node => pushes.TryGetValue(node.Id, out var push) ? With(node, PushParameter, JsonSerializer.Serialize(push))
                : node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind) ? node with { ChildGraph = Rewrite(child) } : node).ToArray()
        };
    }

    /// <summary>The fluids that push themselves, also through others, for the note on their cards. Each placed effect is looked at
    /// alone, because its names are its own. Nothing for an effect whose graph of the Fields has an error, which its own card shows.</summary>
    public static IReadOnlySet<Guid> InLoop(GraphSnapshot graph)
    {
        var found = new HashSet<Guid>();
        EffectNodeSchema.EachEffect(graph, (effect, _) =>
        {
            try
            {
                var hoisted = LocalFieldLowering.Hoist(effect);
                found.UnionWith(Find(hoisted, WorldFieldTable.Extract(hoisted)).Where(item => item.Value.InLoop).Select(item => item.Key));
            }
            catch (InvalidDataException) { }
            return effect;
        });
        return found;
    }

    // Every fluid of an effect in which at least one reads a Field.
    private static Dictionary<Guid, FluidPush> Find(GraphSnapshot effect, WorldFieldTable table)
    {
        var fluids = Fluids(effect).ToArray();
        if (!fluids.Any(ReadsField)) return [];
        var fields = fluids.ToDictionary(fluid => fluid.Id, fluid => FieldOf(fluid, Pin, table));
        // The fluids whose grids a fluid reads: those behind its Field.
        var reads = fields.ToDictionary(item => item.Key, item => FluidsBehind(table, item.Value).Where(fields.ContainsKey).ToArray());
        var reach = reads.Keys.ToDictionary(id => id, Reach);
        var steps = new Dictionary<Guid, int>();
        return fluids.ToDictionary(fluid => fluid.Id, fluid =>
        {
            var step = Step(fluid.Id);
            if (step >= MostSteps) throw new InvalidDataException($"Fluid '{fluid.Name}': more than {MostSteps} fluids push one after the other.");
            return new FluidPush(fields[fluid.Id], step, reach[fluid.Id].Contains(fluid.Id), FillOf(fluid, table));
        });

        HashSet<Guid> Reach(Guid from)
        {
            var found = new HashSet<Guid>();
            var pending = new Stack<Guid>(reads[from]);
            while (pending.TryPop(out var id))
                if (found.Add(id))
                    foreach (var next in reads[id]) pending.Push(next);
            return found;
        }

        // One after the last fluid that it depends on. The fluids of a loop read the frame before, so they share a place.
        int Step(Guid id)
        {
            if (steps.TryGetValue(id, out var known)) return known;
            var step = 0;
            foreach (var other in reach[id])
                if (!reach[other].Contains(id)) step = Math.Max(step, Step(other) + 1);
            return steps[id] = step;
        }
    }

    // The shape is read before the first step, when no fluid has one yet.
    private static int FillOf(GraphNodeSnapshot fluid, WorldFieldTable table)
    {
        var field = FieldOf(fluid, FillPin, table);
        return field < 0 || !FluidsBehind(table, field).Any() ? field : throw new InvalidDataException(
            $"Fluid '{fluid.Name}' is filled by Field '{table.Fields[field].Name}', which is a fluid or has one behind it. Choose a Field with a shape in Filled by, such as an SDF Field.");
    }

    private static int FieldOf(GraphNodeSnapshot fluid, string pin, WorldFieldTable table)
    {
        var (by, label) = pin == Pin ? ("pushed", "Pushed by") : ("filled", "Filled by");
        if (Wire(fluid, pin) is { } wire)
        {
            for (var index = 0; index < table.Fields.Count; ++index)
                if (table.Fields[index].LocalId == wire) return index;
            throw new InvalidDataException($"Fluid '{fluid.Name}': what is wired to {label} is not a Field. Wire the Field output of a Field{(pin == Pin ? " or a fluid" : "")}.");
        }
        var name = Name(fluid, pin);
        if (name.Length == 0) return -1;
        if (table.Find(name) is >= 0 and var row) return row;
        throw new InvalidDataException(table.SceneDepth(name) is not null
            ? $"Fluid '{fluid.Name}' is {by} by '{name}', a Scene Depth Field, which has no {(pin == Pin ? "Force" : "shape")}. Choose another Field in {label}."
            : $"Fluid '{fluid.Name}' is {by} by Field '{name}', which this effect does not have. Choose a Field in {label}, wire one to the pin, or clear the name." +
              (table.Fields.Count == 0 ? "" : $" It has: {string.Join(", ", table.Fields.Select(field => field.Name))}."));
    }

    private static IEnumerable<Guid> FluidsBehind(WorldFieldTable table, int field)
    {
        var seen = new HashSet<int>();
        var pending = new Stack<int>([field]);
        while (pending.TryPop(out var index))
        {
            if (index < 0 || !seen.Add(index)) continue;
            var row = table.Fields[index];
            if (row.Fluid is { } fluid) yield return fluid;
            if (row.Simulation is { } simulation) pending.Push(simulation.Source);
            if (row.Composite is not { } composite) continue;
            pending.Push(composite.First);
            foreach (var step in composite.Steps)
            {
                pending.Push(step.B);
                pending.Push(step.Weight);
            }
        }
    }

    private static IEnumerable<GraphNodeSnapshot> Fluids(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        GpuParticleEditorService.IsFluid(node.Kind) ? [node] : node.ChildGraph is { } child && !GraphLayers.IsLayer(node.Kind) ? Fluids(child) : []);

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, string id, string text) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(parameter => parameter.Id != id), new(id, "string", JsonSerializer.SerializeToElement(text))]
    };

    private static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";
}
