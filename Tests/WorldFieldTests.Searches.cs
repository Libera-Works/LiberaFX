using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Ir;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    private static readonly (string Port, string? Axis)[][] EveryOutput =
    [
        [("influence", null), ("inside", null), ("distance", null), ("count", null)], [("direction", "x"), ("force", "y"), ("nearest", "x"), ("along", null)],
        [("force", "x"), ("velocity", "x"), ("tangent", "x"), ("density", null)], [("captured", null), ("sinceCaptured", null), ("captureOrder", null), ("temperature", null)],
        [("channels", "x"), ("force", "z"), ("distance", null), ("influence", null)]
    ];

    /// <summary>A World Field card: where it stands, and what its pins have. <paramref name="Beside"/>: it reads that far beside the particle.
    /// <paramref name="Enabled"/>: the setting; <paramref name="First"/>: a wire, on for particles up to this number.</summary>
    private sealed record FieldCard(bool Spawn = false, double[]? Beside = null, bool? Enabled = null, double? First = null);

    /// <summary>Leaf: two particles at x = 1 and 2 (and <paramref name="shift"/>) that keep four outputs of a Field in their Color: of one World Field card, or of one card for each output.</summary>
    private static GraphSnapshot Reading(GraphSnapshot fields, string field, (string Port, string? Axis)[] lanes, FieldCard card, bool oneCard = true, double[]? shift = null)
    {
        var system = System("Leaf", (_, output, nodes, edges) =>
        {
            edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "color");
            edges.Add(new(Place(nodes, edges, shift), output.Id, "position"));
            if (card.Spawn) Read(output, nodes, edges);
        }, (_, output, nodes, edges) =>
        {
            if (!card.Spawn) Read(output, nodes, edges);
        }, burst: 2);
        return fields with { Nodes = [.. fields.Nodes, system] };

        // The number of the particle along x, from the number itself: so it is there before the particle has its place.
        static Guid Place(List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges, double[]? more)
        {
            var (id, all, along) = (Node("CpuParticleId"), Node("ScalarToVector3"), Node("MultiplyVector3", Parameter("b", "vector3", new[] { 1d, 0, 0 })));
            nodes.AddRange([id, all, along]);
            edges.AddRange([new(id.Id, all.Id, "a", "value"), new(all.Id, along.Id, "a")]);
            if (more is null) return along.Id;
            var moved = Node("AddVector3", Parameter("b", "vector3", more));
            nodes.Add(moved);
            edges.Add(new(along.Id, moved.Id, "a"));
            return moved.Id;
        }

        void Read(GraphNodeSnapshot output, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges)
        {
            var (rgba, color) = (Node("ComposeVector4"), Node("Vector4ToColor"));
            nodes.AddRange([rgba, color]);
            Guid? shared = null;
            for (var lane = 0; lane < 4; ++lane)
            {
                var (port, axis) = lanes[lane];
                var read = oneCard ? shared ??= Card() : Card();
                if (axis is null) edges.Add(new(read, rgba.Id, "rgba"[lane].ToString(), port));
                else
                {
                    var split = Node(port == "channels" ? "BreakVector4" : "BreakVector3");
                    nodes.Add(split);
                    edges.AddRange([new(read, split.Id, "a", port), new(split.Id, rgba.Id, "rgba"[lane].ToString(), axis)]);
                }
            }
            edges.AddRange([new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);

            Guid Card()
            {
                var node = Node("CpuParticleWorldField", [Parameter("field", "string", field), .. card.Enabled is { } on ? new[] { Parameter("enabled", "bool", on) } : []]);
                nodes.Add(node);
                if (card.Beside is { } beside) edges.Add(new(Place(nodes, edges, beside), node.Id, "position"));
                if (card.First is { } last)
                {
                    var (id, test) = (Node("CpuParticleId"), Node("Compare", Parameter("operation", "enum:e9778c40-209b-4ce8-918d-35c000000010", 0), Parameter("b", "float", last + .5)));
                    nodes.AddRange([id, test]);
                    edges.AddRange([new(id.Id, test.Id, "a", "value"), new(test.Id, node.Id, "enabled", "condition")]);
                }
                return node.Id;
            }
        }
    }

    /// <summary>#520, #521, #523: a World Field card searches its Field once for all its outputs, at the place that it is given, and not at all while it is off: in Spawn and
    /// Update, for World and Local Fields. What an output says is the same to the bit, whatever else the card gives.</summary>
    public static void Searches()
    {
        static GraphSnapshot Local(GraphSnapshot document)
        {
            var world = GraphLayers.Find(document, GraphLayer.Field)!;
            return WithLocal(document with { Nodes = [.. document.Nodes.Where(node => node.Id != world.Id)] }, [], [.. world.ChildGraph!.Nodes], [.. world.ChildGraph.Connections]);
        }
        static string Text((double[] One, double[] Two) values) => string.Join(", ", values.One) + " | " + string.Join(", ", values.Two);
        static bool Same((double[] One, double[] Two) a, (double[] One, double[] Two) b) => a.One.SequenceEqual(b.One) && a.Two.SequenceEqual(b.Two);
        var world = WithKindFields(new GraphSnapshot([], []), 1);
        // The Trail of the Leaf itself: a Field that only a search finds something in.
        var trail = WithLocal(new GraphSnapshot([], []), [], [Kind("WorldFieldDerived", "Trail", ("system", "Leaf"), ("radius", .5))]);
        foreach (var (where, fields, names) in new[] { ("World", world, new[] { "Kinds", "Bounds", "Masked", "Ball", "Line speed" }), ("Local", Local(world), ["Kinds", "Ball"]), ("Local", trail, ["Trail"]) })
        foreach (var name in names)
        foreach (var spawn in new[] { false, true })
        {
            var told = false;
            foreach (var outputs in EveryOutput)
            {
                var card = new FieldCard(spawn);
                var what = $"{where} Field '{name}', {(spawn ? "Spawn" : "Update")}, {string.Join(", ", outputs.Select(item => item.Port))}: ";
                var (one, alone) = (Leaves(Reading(fields, name, outputs, card), 3), Leaves(Reading(fields, name, outputs, card, oneCard: false), 3));
                Require(Same(one, alone), what + $"one card gives {Text(one)}, a card for each gives {Text(alone)}.");
                told |= one.One.Any(value => value != 0);
            }
            Require(told, $"{where} Field '{name}' says something.");
        }

        // At a place (#520): what a particle that stands there reads at itself.
        foreach (var (where, fields) in new[] { ("World", world), ("Local", Local(world)) })
        foreach (var name in new[] { "Ball", "Bounds", "Noise" })
        {
            double[] beside = [.25, .5, -.25];
            var there = Leaves(Reading(fields, name, EveryOutput[1], new(), shift: beside), 3);
            foreach (var spawn in new[] { false, true })
                Require(Same(Leaves(Reading(fields, name, EveryOutput[1], new(spawn, beside)), 3), there), $"{where} Field '{name}' is read at the given place, {(spawn ? "Spawn" : "Update")}.");
            Require(!Same(Leaves(Reading(fields, name, EveryOutput[1], new()), 3), there), $"{where} Field '{name}' is another one at the particle.");
        }

        // Off (#521): nothing near, and the distance is the Field's radius. A wire switches each particle alone.
        foreach (var (where, fields) in new[] { ("World", world), ("Local", Local(world)) })
        foreach (var spawn in new[] { false, true })
        {
            var outputs = EveryOutput[0];
            double[] nothing = [0, 0, 3, 0];
            var what = $"{where} Field, {(spawn ? "Spawn" : "Update")}: ";
            var on = Leaves(Reading(fields, "Ball", outputs, new(spawn)), 3);
            Require(!on.One.SequenceEqual(nothing) && !on.Two.SequenceEqual(nothing), what + "the ball is near: " + Text(on));
            Require(Same(Leaves(Reading(fields, "Ball", outputs, new(spawn, Enabled: true)), 3), on), what + "Enabled as it is changes nothing.");
            var off = Leaves(Reading(fields, "Ball", outputs, new(spawn, Enabled: false)), 3);
            Require(off.One.SequenceEqual(nothing) && off.Two.SequenceEqual(nothing), what + "off is as with nothing near: " + Text(off));
            var half = Leaves(Reading(fields, "Ball", outputs, new(spawn, First: 1)), 3);
            Require(half.One.SequenceEqual(on.One) && half.Two.SequenceEqual(nothing), what + "a wire switches the second particle off: " + Text(half));
            var push = Leaves(Reading(fields, "Ball", EveryOutput[2], new(spawn, Enabled: false)), 3);
            Require(push.One.All(value => value == 0) && push.Two.All(value => value == 0), what + "a card that is off does not push: " + Text(push));
            Require(Leaves(Reading(fields, "Ball", [("nearest", "x"), ("nearest", "y"), ("nearest", "z"), ("distance", null)], new(spawn, [.25, .5, 0], Enabled: false)), 3)
                .Two.SequenceEqual([2.25, .5, 0, 3]), what + "the nearest point of a card that is off is the place.");
        }
        SearchInstructions(world);
    }

    // The instructions of both targets: one search for a card, and its other outputs right behind it on the GPU.
    private static void SearchInstructions(GraphSnapshot fields)
    {
        static List<IrListed> Programs(GraphSnapshot graph)
        {
            var programs = new List<IrListed>();
            IrListing.Listener = programs.Add;
            try { _ = SpawnableGroupPackage.Compile(graph); }
            finally { IrListing.Listener = null; }
            return programs;
        }
        static string[] Cpu(GraphSnapshot graph) => [.. Programs(graph).Where(listed => listed.Target == "CPU")
            .Select(listed => string.Join(' ', listed.Program.Instructions.Select(listed.Names.Settings).Where(name => name.StartsWith("CpuParticleWorldField", StringComparison.Ordinal)).Select(name => name.Split(' ')[0][21..])))
            .Where(text => text.Length > 0).Distinct()];
        static IrInstruction[] Gpu(GraphSnapshot graph)
        {
            _ = RunsOnTests.Switch((graph with { AutoDestroyWhenIdle = false }).Alike(), graph.Nodes.Single(node => node.Name == "Leaf").Id, out var switched);
            return [.. Programs(switched).Where(listed => listed.Target == "GPU").Select(listed => listed.Program.Instructions.ToArray()).First(items => items.Any(item => item.Operation.Op == IrOp.WorldField))];
        }
        foreach (var spawn in new[] { false, true })
        {
            var card = new FieldCard(spawn);
            (string, string?)[] single = [("force", "x"), ("force", "y"), ("force", "z"), ("force", "x")];
            Require(Cpu(Reading(fields, "Ball", single, card)) is ["Vec3"], "One output at the particle keeps its own small read.");
            Require(Cpu(Reading(fields, "Ball", EveryOutput[0], card)) is ["Values"], "Four outputs of one card are one search: " + string.Join(" | ", Cpu(Reading(fields, "Ball", EveryOutput[0], card))));
            Require(Cpu(Reading(fields, "Ball", EveryOutput[0], card, oneCard: false)) is ["Scalar Scalar Scalar Scalar"], "Four cards are four searches.");
            foreach (var more in new FieldCard[] { new(spawn, [1, 0, 0]), new(spawn, Enabled: false), new(spawn, First: 1) })
                Require(Cpu(Reading(fields, "Ball", EveryOutput[1], more)) is ["Values"], "A place or Enabled takes no search more.");

            foreach (var (one, inputs) in new (FieldCard, int)[] { (card, 1), (new(spawn, [1, 0, 0]), 1), (new(spawn, Enabled: true), 1), (new(spawn, Enabled: false), 2), (new(spawn, First: 1), 2) })
            {
                var items = Gpu(Reading(fields, "Ball", EveryOutput[0], one));
                var first = Array.FindIndex(items, item => item.Operation.Op == IrOp.WorldField);
                Require(items.Count(item => item.Operation.Op == IrOp.WorldField) == 1 && items[first].Inputs.Count() == inputs &&
                    items[(first + 1)..(first + 4)].All(item => item.Operation.Op == IrOp.WorldFieldOutput && item.Inputs.Single().Value == items[first]),
                    "GPU: one search, and the three other outputs right behind it: " + string.Join(' ', items.Select(item => item.Operation.Op)));
            }
            Require(Gpu(Reading(fields, "Ball", EveryOutput[0], card, oneCard: false)) is var four && four.Count(item => item.Operation.Op == IrOp.WorldField) == 4 &&
                four.All(item => item.Operation.Op != IrOp.WorldFieldOutput), "GPU: four cards are four searches.");
        }
        // Force and influence of Collide Field are one search as well, on both.
        var bouncing = Programs(CollideField(out _));
        Require(bouncing.Where(listed => listed.Target == "GPU").Max(listed => listed.Program.Instructions.Count(item => item.Operation.Op == IrOp.WorldField)) == 2, "Collide Field and a World Field card on the GPU are two searches.");
        Require(bouncing.Where(listed => listed.Target == "CPU").Max(listed => listed.Program.Instructions.Count(item => listed.Names.Settings(item).StartsWith("CpuParticleWorldField", StringComparison.Ordinal))) == 2,
            "Collide Field and a World Field card on the CPU are two searches.");
    }
}
