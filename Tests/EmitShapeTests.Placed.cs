using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

internal static partial class EmitShapeTests
{
    /// <summary>
    /// A placed effect emits from the shapes of its own Attribute Graph (#377): once, in a node of a placed effect, twice in one
    /// parent, and in a parent that emits from another shape of the same name. Places are those of the effect alone.
    /// </summary>
    private static void VerifyPlaced(string library)
    {
        var twist = ProceduralGeometryGraph.CreateModifier(Array.IndexOf(ProceduralResourceSchema.ModifierNames, "Twist"));
        var twisted = Shape("Box", "Solid", ShapeCards.Recipe("Box") with { Size = [2, 1, 1], Modifiers = [twist with { Values = [40, .. twist.Values.Skip(1)] }] });
        var ball = Shape("Sphere", "Solid", ShapeCards.Recipe("Sphere") with { Size = [6, 6, 6] });
        GraphSnapshot Still(GraphNodeSnapshot shape, string pick) => Scene([shape], FromShape("Solid", pick, follow: true)) with { WarmupTime = 0, FixedSeed = 1, AutoDestroyWhenIdle = false };
        EffectNodeAssets.LoadedEffect File(string name, GraphSnapshot root) => new(Path.GetFullPath(name + ".lfxproj"), root, "1", []);
        List<double[]>[] Alone(GraphSnapshot graph, double[] owner) => EffectNodePlayTests.Points(graph, owner, library);
        void Same(string label, List<double[]>[] expected, List<double[]>[] actual)
        {
            var (before, after) = (expected.Select(EffectNodePlayTests.Cloud.Of).ToArray(), actual.Select(EffectNodePlayTests.Cloud.Of).ToArray());
            Require(before[^1].Count > 50, $"{label}: {before[^1].Count} particles are too few to compare.");
            Require(before.Zip(after).All(pair => pair.First.Is(pair.Second)), $"{label}: alone {before[^1]}, placed {after[^1]}.");
        }
        List<double[]>[] Sum(params List<double[]>[][] parts) => [.. parts[0].Select((_, step) => parts.SelectMany(part => part[step]).ToList())];

        foreach (var (shape, pick) in new[] { (twisted, "inside"), (twisted, "surface"), (twisted, "points"), (ball, "inside"), (ball, "surface") })
        {
            var label = $"{(shape == ball ? "ball" : "twisted box")}, {pick}, placed";
            var root = Still(shape, pick);
            var once = EffectNodePlayTests.Parent(File("solid", root));
            var alone = Alone(root, EffectNodePlayTests.Away);
            Same(label, alone, Alone(once, EffectNodePlayTests.Away));
            Same(label + " in a placed effect", alone, Alone(EffectNodePlayTests.Parent(File("nested", once)), EffectNodePlayTests.Away));
            Same(label + " twice", Sum([.. EffectNodePlayTests.Places.Select(place => Alone(root, EffectNodePlayTests.Translation(place)))]),
                Alone(EffectNodePlayTests.Parent(File("solid", root), EffectNodePlayTests.Places), EffectNodePlayTests.Translation([0, 0, 0])));
            // The parent's own shape has the same name and another form.
            var own = Still(shape == ball ? twisted : ball, "inside");
            var both = once with { Nodes = [.. once.Nodes, .. own.Nodes], Connections = [.. once.Connections, .. own.Connections] };
            Same(label + " beside the parent's shape of that name", Sum(alone, Alone(own, EffectNodePlayTests.Away)), Alone(both, EffectNodePlayTests.Away));
        }

        // Make Unique: a group has no Attribute Graph, so the shape becomes one of the parent's, beside its own of that name.
        var inner = Still(twisted, "surface");
        var parent = EffectNodePlayTests.Parent(File("solid", inner));
        var large = Still(ball, "inside");
        parent = parent with { Nodes = [.. parent.Nodes, .. large.Nodes], Connections = [.. parent.Connections, .. large.Connections] };
        var editor = new GraphWorkspaceViewModel(new UndoRedoManager());
        editor.InitializeFromSnapshot(parent);
        var before = editor.CreateSnapshot();
        editor.MakeEffectUnique(before.Nodes.Single(EffectNodeSchema.IsEffect).Id);
        var unique = editor.CreateSnapshot();
        Require(!unique.Nodes.Any(EffectNodeSchema.IsEffect) && PointSetTable.Names(unique).Order().SequenceEqual(["Solid", "Solid 2"]) &&
            editor.PointSetUses("Solid") == 1 && editor.PointSetUses("Solid 2") == 1, "Make Unique gives the shape a free name, and its reader follows.");
        Same("made unique", Alone(parent, EffectNodePlayTests.Away), Alone(unique with { FixedSeed = 1, AutoDestroyWhenIdle = false }, EffectNodePlayTests.Away));
        // Undo reads a placed effect from its file, and this one has none: the saved forms are compared.
        Require(editor.History.Undo() && GraphSnapshot.ContentEquals(EffectNodeAssets.StripCopies(before), EffectNodeAssets.StripCopies(editor.CreateSnapshot())), "Make Unique is one undo step.");

        // The Spawn step of GPU particles plays in the engines only: here the placed program reads the set of its own effect.
        var gpu = PointSetGpuTests.Graph();
        gpu = gpu with
        {
            Nodes = [.. gpu.Nodes.Select(node =>
            {
                if (node.Kind == GraphLayers.AttributeKind) return node with { ChildGraph = new([.. node.ChildGraph!.Nodes, twisted], node.ChildGraph.Connections) };
                if (node.KindDomain != "GpuParticle") return node;
                var state = GpuParticleEditorService.ReadState(node);
                return GpuParticleEditorService.WithState(node, state with { Program = state.Program with
                    { Flow = [.. state.Program.Flow.Select(step => step.Kind == FlowKind.Spawn ? step with { SpawnShape = new() { PointSet = "Solid", Picked = "inside" } } : step)] } });
            })]
        };
        var placed = EffectNodePlayTests.Parent(File("gpu", gpu));
        SpawnableGroupPackage.Compile(placed);
        SpawnableGroupPackage.Compile(EffectNodePlayTests.Parent(File("nested-gpu", placed)));
        SpawnableGroupPackage.Compile(EffectNodePlayTests.Parent(File("gpu", gpu), EffectNodePlayTests.Places));
        Console.WriteLine("Emit from Shape: placed effects emit from their own shapes, at two depths, twice, and beside a shape of the same name.");
    }
}
