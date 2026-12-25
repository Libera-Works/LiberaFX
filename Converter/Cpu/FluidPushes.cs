using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Converter.Cpu;

/// <summary>What the pin "Pushed by" of a fluid is in the package: the index of its Field in the Field table (-1: none), its place
/// among the fluids of the effect (a fluid steps after those that push it), and whether it pushes itself, also through others.</summary>
public sealed record FluidPush(int PushedBy, int StepOrder, bool InLoop)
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
    // Compile time only: the Field of the wire, and what the Field table says.
    private const string WireParameter = "liberafxPushedByWire", PushParameter = "liberafxFluidPush";
    private const int MostSteps = 256; // kLbFluidSteps

    public static bool IsPin(GraphConnectionSnapshot edge, IReadOnlySet<Guid> fluids) =>
        edge.TargetPortId == Pin && fluids.Contains(edge.TargetNodeId);

    /// <summary>The name of the Field that pushes the fluid, when no wire does. Empty for none.</summary>
    public static string Name(GraphNodeSnapshot fluid) => Wire(fluid) is null ? Text(fluid, Pin).Trim() : "";

    internal static Guid? Wire(GraphNodeSnapshot fluid) => Guid.TryParse(Text(fluid, WireParameter), out var id) ? id : null;

    internal static GraphNodeSnapshot WithWire(GraphNodeSnapshot fluid, Guid field) => With(fluid, WireParameter, field.ToString("N"));

    /// <summary>What <see cref="Bind"/> found, or null when the graph was not bound to a Field table.</summary>
    public static FluidPush? Read(GraphNodeSnapshot fluid) =>
        Text(fluid, PushParameter) is { Length: > 0 } text ? JsonSerializer.Deserialize<FluidPush>(text) : null;

    public static bool IsPushed(GraphNodeSnapshot fluid) => Wire(fluid) is not null || Name(fluid).Length > 0;

    /// <summary>Gives every pushed fluid its Field, its place in the order and whether it is in a loop. used: the names of the
    /// Fields that push.</summary>
    internal static GraphSnapshot Bind(GraphSnapshot effect, WorldFieldTable table, ISet<string> used)
    {
        var pushes = Find(effect, table);
        if (pushes.Count == 0) return effect;
        foreach (var push in pushes.Values.Where(push => push.PushedBy >= 0)) used.Add(table.Fields[push.PushedBy].Name);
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
                var hoisted = LocalFieldLowering.HoistProviders(effect);
                found.UnionWith(Find(hoisted, WorldFieldTable.Extract(hoisted)).Where(item => item.Value.InLoop).Select(item => item.Key));
            }
            catch (InvalidDataException) { }
            return effect;
        });
        return found;
    }

    // Every fluid of an effect in which at least one is pushed.
    private static Dictionary<Guid, FluidPush> Find(GraphSnapshot effect, WorldFieldTable table)
    {
        var fluids = Fluids(effect).ToArray();
        if (!fluids.Any(IsPushed)) return [];
        var fields = fluids.ToDictionary(fluid => fluid.Id, fluid => FieldOf(fluid, table));
        // The fluids whose grids a fluid reads: those behind its Field.
        var reads = fields.ToDictionary(item => item.Key, item => FluidsBehind(table, item.Value).Where(fields.ContainsKey).ToArray());
        var reach = reads.Keys.ToDictionary(id => id, Reach);
        var steps = new Dictionary<Guid, int>();
        return fluids.ToDictionary(fluid => fluid.Id, fluid =>
        {
            var step = Step(fluid.Id);
            if (step >= MostSteps) throw new InvalidDataException($"Fluid '{fluid.Name}': more than {MostSteps} fluids push one after the other.");
            return new FluidPush(fields[fluid.Id], step, reach[fluid.Id].Contains(fluid.Id));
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

    private static int FieldOf(GraphNodeSnapshot fluid, WorldFieldTable table)
    {
        if (Wire(fluid) is { } wire)
        {
            for (var index = 0; index < table.Fields.Count; ++index)
                if (table.Fields[index].LocalId == wire) return index;
            throw new InvalidDataException($"Fluid '{fluid.Name}': what is wired to Pushed by is not a Field that can push. Wire the Field output of a Field or a fluid.");
        }
        var name = Name(fluid);
        if (name.Length == 0) return -1;
        if (table.Find(name) is >= 0 and var row) return row;
        throw new InvalidDataException(table.SceneDepth(name) is not null
            ? $"Fluid '{fluid.Name}' is pushed by '{name}', a Scene Depth Field, which has no Force. Choose another Field in Pushed by."
            : $"Fluid '{fluid.Name}' is pushed by Field '{name}', which this effect does not have. Choose a Field in Pushed by, wire one to the pin, or clear the name." +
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
