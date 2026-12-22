using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Bake;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Procedural;

namespace LiberaFx.Tests;

internal static partial class EmitShapeTests
{
    /// <summary>
    /// The inside of solids that no formula stands for (#192 step 4): no place lies outside, a thick and a thin part get
    /// places by their volume, and the weights by volume are in the package only for a reader of the inside.
    /// </summary>
    private static void VerifyInside(Native native)
    {
        ProceduralModifier With(string name, float value)
        {
            var modifier = ProceduralGeometryGraph.CreateModifier(Array.IndexOf(ProceduralResourceSchema.ModifierNames, name));
            return modifier with { Values = [value, .. modifier.Values.Skip(1)] };
        }
        GraphNodeSnapshot Solid(string shape, float[] size, params ProceduralModifier[] modifiers) => Shape(shape, "Solid", ShapeCards.Recipe(shape) with { Size = size, Modifiers = modifiers });
        var taper = With("Taper", .2f);
        var solids = new (string Label, GraphNodeSnapshot Node)[]
        {
            ("tapered box", Solid("Box", [2, 4, 2], taper)), ("tapered sphere", Solid("Sphere", [2, 3, 2], taper)),
            ("twisted box", Solid("Box", [2, 1, 1], With("Twist", 40))), ("capsule", Solid("Capsule", [1, 3, 1]))
        };
        foreach (var (label, node) in solids)
        {
            var scene = Dense(Scene([node], FromShape("Solid", "inside")));
            GraphValidator.ValidateDocument(scene);
            var set = PointSetTable.Extract(EmitShapeLowering.Lower(scene)).Sets.Single();
            Require(set.Weighting?.Attribute == PointSetWeighting.VolumeAttribute, $"{label}: only the set of the inside is in the package.");
            using var limit = new CancellationTokenSource(TimeSpan.FromSeconds(20));
            var frame = ProceduralMeshPreview.Render(node, 0, limit.Token);
            var faces = ShapeAbilities.Faces(frame.Positions, frame.Indices, frame.Pivot);
            Require(faces is { Ability: ShapeAbility.Solid, Middle: not null }, $"{label} is a solid.");
            double[] Skin(int vertex) => [.. Enumerable.Range(0, 3).Select(lane => (double)frame.Positions[vertex * 3 + lane] - frame.Pivot[lane])];
            var corners = frame.Indices.Select(Skin).ToArray();
            var places = native.Particles(scene);
            Require(places.Length > 2000, $"{label}: {places.Length} particles are too few.");
            // Pulled in by a thousandth: a place on the skin itself has no clear answer.
            Require(places.All(place => Within(corners, [.. Enumerable.Range(0, 3).Select(lane => faces.Middle![lane] + (place[lane] - faces.Middle[lane]) * .999)])), $"{label}: every place is inside.");
            // Lanes 3 to 5 hold the colour, which the scene takes from Normal.
            Require(places.All(place => Outwards(place, faces.Middle!)), $"{label}: the normal is the direction from the middle: " + string.Join("; ", places.Where(place => !Outwards(place, faces.Middle!)).Take(4).Select(place => string.Join(", ", Enumerable.Range(0, 6).Select(lane => place[lane].ToString("0.0000"))))) + " around " + string.Join(", ", faces.Middle!));
            // The share of the lower and of the inner half of the volume, against a fine grid of the solid.
            var low = Enumerable.Range(0, 3).Select(lane => corners.Min(corner => corner[lane])).ToArray();
            var high = Enumerable.Range(0, 3).Select(lane => corners.Max(corner => corner[lane])).ToArray();
            const int cells = 20;
            var grid = (from x in Enumerable.Range(0, cells) from y in Enumerable.Range(0, cells) from z in Enumerable.Range(0, cells)
                        select new[] { x, y, z }.Select((cell, lane) => low[lane] + (cell + .5) / cells * (high[lane] - low[lane])).ToArray()).AsParallel().Where(point => Within(corners, point)).ToArray();
            for (var lane = 0; lane < 3; lane++)
                foreach (var part in new[] { .25, .5, .75 })
                {
                    var height = low[lane] + part * (high[lane] - low[lane]);
                    var expected = grid.Count(point => point[lane] < height) / (double)grid.Length;
                    var actual = places.Count(place => place[lane] < height) / (double)places.Length;
                    Require(Math.Abs(expected - actual) < .05, $"{label}: {actual:P1} of the places are below {part} of lane {lane}, and {expected:P1} of the volume.");
                }
        }
        // The surface alone has no weights; beside the inside both sets are there, and each has its own.
        var tapered = solids[0].Node;
        Require(PointSetTable.Extract(EmitShapeLowering.Lower(Scene([tapered], FromShape("Solid", "surface")))).Sets.Single().Weighting is null, "The surface is not weighed.");
        var info = Node("PointSetInfo", ("pointSet", "string", "Solid"));
        var both = PointSetTable.Extract(EmitShapeLowering.Lower(Scene([tapered], FromShape("Solid", "inside"), more: [info]))).Sets;
        Require(both.Count == 2 && both.Single(set => set.Name == "Solid").Weighting is null, "Another reader keeps the plain set.");
        // Refused: bent so far that the middle does not see all faces, moving, and with weights of its own.
        string Refused(GraphSnapshot scene) => Failure(scene) ?? "nothing";
        var horn = Solid("Capsule", [.5f, 6, .5f], With("Bend", 170));
        Require(Refused(Scene([horn], FromShape("Solid", "inside"))).Contains(EmitShapes.Text("Bent", "Solid"), StringComparison.Ordinal), "A horn that is bent far cannot be filled.");
        var moving = Solid("Box", [2, 4, 2], taper with { Flags = taper.Flags | 16 });
        Require(Refused(Scene([moving], FromShape("Solid", "inside"))).Contains(EmitShapes.Text("Moves", "Solid"), StringComparison.Ordinal), "A moving shape cannot be filled: " + Refused(Scene([moving], FromShape("Solid", "inside"))));
        var inside = Scene([tapered], FromShape("Solid", "inside"));
        void Stops(GraphSnapshot scene, string reason, string label) =>
            Require(Refused(scene).Contains(EmitShapes.Text(reason, "Solid"), StringComparison.Ordinal), $"{label}: {Refused(scene)}");
        Stops(Behind(inside, Node(PointSetTable.WeightKind, ("attribute", "string", "Position"), ("lane", "string", "y"))), "Weighted", "Weights belong to the surface");
        Stops(Behind(inside, Node(PointSetConstraintCompilation.Kind)), "Moves", "A constraint moves the points");
        // Frozen points: the output carries them, and the live shape behind it is not read.
        var live = Behind(inside, null);
        var output = GraphLayers.Find(live, GraphLayer.Attribute)!.ChildGraph!.Nodes.Single(node => node.Kind.Value == PointSetTable.OutputKind);
        var frozen = PointSetBaker.FrozenParameters(output, PointSetBaker.Freeze(live, output, PreviewNativeLibrary.ResolveLibraryPath()));
        Stops(InAttributes(live, graph => graph with { Nodes = [.. graph.Nodes.Select(node => node.Id == output.Id ? node with { Parameters = frozen } : node)] }), "NotReady", "Frozen points");
        // A value from a wire: the game or a Live input could change it, though nothing animates it. With and without a modifier.
        // No node of the Attribute Graph gives a value today, so the document is refused first; the reason stands behind that.
        foreach (var (label, node) in new[] { ("tapered box", tapered), ("bare sphere", Solid("Sphere", [1, 1, 1])) })
        {
            var stage = ProceduralGeometryGraph.Rows(ProceduralResourceSchema.ReadEffective(node))[^1].Id;
            var wired = Node("FloatX4");
            var scene = InAttributes(Scene([node], FromShape("Solid", "inside")), graph => new([.. graph.Nodes, wired],
                [.. graph.Connections, new(wired.Id, node.Id, ProceduralResourceSchema.Port(stage, 0), "value")]));
            Require(Failure(scene)?.Contains("is not usable in the Attribute Graph", StringComparison.Ordinal) == true, $"{label}: a value cannot be wired: {Failure(scene)}");
            var source = EmitShapes.Find(scene, "Solid")!;
            Require(source.Bare is null && EmitShapes.ExportRefusal(source, EmitPick.Inside) == "Moves", $"{label}: a wired value counts as moving.");
        }

        // The Spawn step of GPU particles reads the same set.
        var gpu = PointSetGpuTests.Graph();
        gpu = gpu with
        {
            Nodes = [.. gpu.Nodes.Select(node =>
            {
                if (node.Kind == GraphLayers.AttributeKind) return node with { ChildGraph = new([.. node.ChildGraph!.Nodes, tapered], node.ChildGraph.Connections) };
                var state = GpuParticleEditorService.ReadState(node);
                return GpuParticleEditorService.WithState(node, state with { Program = state.Program with
                    { Flow = [.. state.Program.Flow.Select(step => step.Kind == FlowKind.Spawn ? step with { SpawnShape = new() { PointSet = "Solid", Picked = "inside" } } : step)] } });
            })]
        };
        var lowered = EmitShapeLowering.Lower(gpu);
        Require(GpuPointSets.Used(GpuParticleEditorService.ReadState(lowered.Nodes.Single(node => node.KindDomain == "GpuParticle")).Program).Contains("Solid (inside)"), "The GPU Spawn step reads the set of the inside.");
        SpawnableGroupPackage.Compile(gpu);
    }

    private static GraphSnapshot Dense(GraphSnapshot scene) => scene with
    {
        Nodes = [.. scene.Nodes.Select(node => node.Kind.Value != "CpuParticle" ? node : node with
        {
            Parameters = [.. node.Parameters!.Where(value => value.Id is not "rate" and not "capacity"),
                new("rate", "float", JsonSerializer.SerializeToElement(8000.0)), new("capacity", "int", JsonSerializer.SerializeToElement(4096))]
        })]
    };

    // The shape card's name becomes an output, with a card before it.
    private static GraphSnapshot Behind(GraphSnapshot scene, GraphNodeSnapshot? between) => InAttributes(scene, graph =>
    {
        var card = graph.Nodes.Single();
        var output = Node(PointSetTable.OutputKind, ("name", "string", ShapeCards.Name(card)));
        var source = card with { Parameters = [.. card.Parameters!.Where(value => value.Id != ShapeCards.NameParameter)] };
        return between is null ? new([source, output], [new(card.Id, output.Id, "model", "value")])
            : new([source, between, output], [new(card.Id, between.Id, "value", "value"), new(between.Id, output.Id, "model", "value")]);
    });

    private static GraphSnapshot InAttributes(GraphSnapshot scene, Func<GraphSnapshot, GraphSnapshot> change)
    {
        var layer = GraphLayers.Find(scene, GraphLayer.Attribute)!;
        return scene with { Nodes = [.. scene.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = change(layer.ChildGraph!) } : node)] };
    }

    private static bool Outwards(Lanes place, float[] middle)
    {
        var arm = Enumerable.Range(0, 3).Select(lane => place[lane] - middle[lane]).ToArray();
        var length = Math.Sqrt(arm.Sum(value => value * value));
        return length < 1e-3 || Enumerable.Range(0, 3).All(lane => Math.Abs(arm[lane] / length - place[lane + 3]) < 1e-3);
    }

    // The faces around a point fill the whole view from the inside, and nothing of it from the outside (the winding number).
    private static bool Within(double[][] corners, double[] point)
    {
        var angle = 0.0;
        for (var i = 0; i < corners.Length; i += 3)
        {
            var (ax, ay, az) = (corners[i][0] - point[0], corners[i][1] - point[1], corners[i][2] - point[2]);
            var (bx, by, bz) = (corners[i + 1][0] - point[0], corners[i + 1][1] - point[1], corners[i + 1][2] - point[2]);
            var (cx, cy, cz) = (corners[i + 2][0] - point[0], corners[i + 2][1] - point[1], corners[i + 2][2] - point[2]);
            var (a, b, c) = (Math.Sqrt(ax * ax + ay * ay + az * az), Math.Sqrt(bx * bx + by * by + bz * bz), Math.Sqrt(cx * cx + cy * cy + cz * cz));
            var volume = ax * (by * cz - bz * cy) + ay * (bz * cx - bx * cz) + az * (bx * cy - by * cx);
            angle += 2 * Math.Atan2(volume, a * b * c + (ax * bx + ay * by + az * bz) * c + (bx * cx + by * cy + bz * cz) * a + (cx * ax + cy * ay + cz * az) * b);
        }
        return Math.Abs(angle) > 2 * Math.PI;
    }
}
