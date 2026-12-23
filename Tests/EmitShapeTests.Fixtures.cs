using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets.Files;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

internal static partial class EmitShapeTests
{
    /// <summary>
    /// Engine fixtures (#192): particles that stand where Emit from Shape puts them on a sphere of radius 1, from its surface
    /// (a Point Set) and from its inside (the formula, and, for a sphere with a twist, the Point Set with weights by volume); on the points of a text (#116); and on the three points of a file (#115, Godot only). emit-shape-*.lfxp: CPU
    /// particles, their system (each effect has its own) in emit-shape-*.node.txt;
    /// gpu-emit-shape-*.lfxp: 64 GPU particles of a Spawn step with that shape, 256 on the text (the first 64 do not reach the end of the word). Unity binds their node
    /// by the id in gpu-emit-shape-*.node.txt. Read by emit_from_shape_smoke.gd, Unreal's Libera.Runtime.EmitFromShape and Unity's LiberaEmitFromShapeVerification.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        foreach (var (name, pick) in new[] { ("surface", "surface"), ("inside", "inside"), ("solid", "inside"), ("text", "points"), ("file", "points") })
        {
            var shapes = name == "text" ? Word() : name == "file" ? FromFile() : new GraphSnapshot([Ball(name == "solid")], []);
            var cpu = Still(Scene(shapes, FromShape("Ball", pick, follow: true)));
            File.WriteAllBytes(Path.Combine(directory, $"emit-shape-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(cpu)));
            File.WriteAllText(Path.Combine(directory, $"emit-shape-{name}.node.txt"), cpu.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
            var gpu = PointSetGpuTests.Graph("""
                @Position = float3(0, 0, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 100;
                @Size = float2(1, 1);
                @Color = float4(1, 1, 1, 1);
                """, particles: name == "text" ? 256u : 64u);
            gpu = gpu with
            {
                Nodes = [.. gpu.Nodes.Select(node =>
                {
                    if (node.Kind == GraphLayers.AttributeKind) return node with { ChildGraph = shapes };
                    var state = GpuParticleEditorService.ReadState(node);
                    return GpuParticleEditorService.WithState(node, state with
                    {
                        Program = state.Program with
                        {
                            Flow = [.. state.Program.Flow.Select(step => step.Kind == FlowKind.Spawn ? step with { SpawnShape = new() { PointSet = "Ball", Picked = pick } } : step)]
                        }
                    });
                })]
            };
            File.WriteAllBytes(Path.Combine(directory, $"gpu-emit-shape-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(gpu)));
            File.WriteAllText(Path.Combine(directory, $"gpu-emit-shape-{name}.node.txt"), gpu.Nodes.Single(node => node.KindDomain == "GpuParticle").Id.ToString("D"));
        }
    }

    // #116: the start text of a Text card, about 1.9 m wide, under the name that the emitters ask for.
    private static GraphSnapshot Word()
    {
        var text = Node(TextPointSource.TextKind, ("size", "float", .45), ("spacing", "float", .03));
        var output = Node(PointSetTable.OutputKind, ("name", "string", "Ball"));
        return new([text, output], [new(text.Id, output.Id, "model", "points")]);
    }

    // #115: a scan of three points in centimetres, Z up, front to -Y. In the effect: half a metre in front, half a metre to the right, 0.8 m up.
    private static readonly double[][] FilePoints = [[0, 0, .5], [.5, 0, 0], [0, .8, 0]];

    private static GraphSnapshot FromFile()
    {
        var ply = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\nproperty float z\nend_header\n0 -50 0\n-50 0 0\n0 0 80\n"u8.ToArray();
        var settings = PointFileSettings.Usual("Three.ply") with { MetresPerUnit = .01 };
        var file = PointFileCard.With(PointFileCard.With(Node(PointFileCard.NodeKind), "Three.ply", settings), PointFileImport.Import("Three.ply", ply, settings));
        var output = Node(PointSetTable.OutputKind, ("name", "string", "Ball"));
        return new([file, output], [new(file.Id, output.Id, "model", "points")]);
    }

    // A twist about its axis leaves a sphere as it is, but no formula stands for it any more.
    private static GraphNodeSnapshot Ball(bool twisted)
    {
        var twist = ProceduralGeometryGraph.CreateModifier(0);
        var recipe = ShapeCards.WithRadius(ShapeCards.Recipe("Sphere"), 1);
        return Shape("Sphere", "Ball", twisted ? recipe with { Modifiers = [twist with { Values = [90, .. twist.Values.Skip(1)] }] } : recipe);
    }

    // Many particles at once that hardly move: no velocity from the shape, and one frame of gravity is 3 mm.
    private static GraphSnapshot Still(GraphSnapshot scene)
    {
        GraphSnapshot Without(GraphSnapshot graph) => graph with
        {
            Connections = [.. graph.Connections.Where(edge => edge.TargetPortId != "velocity" || graph.Nodes.All(node => node.Id != edge.SourceNodeId || node.Kind.Value != EmitShapes.NodeKind))],
            Nodes = [.. graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Without(child) } : node)]
        };
        scene = Without(scene);
        return scene with
        {
            Nodes = [.. scene.Nodes.Select(node => node.Kind.Value != "CpuParticle" ? node : node with
            {
                Parameters = [.. node.Parameters!.Where(value => value.Id is not "rate" and not "capacity"),
                    new("rate", "float", JsonSerializer.SerializeToElement(6000.0)), new("capacity", "int", JsonSerializer.SerializeToElement(512))]
            })]
        };
    }

    // The same expectations as the engine's, on Core alone.
    private static void VerifyFixtures(Native native)
    {
        foreach (var (pick, twisted) in new[] { ("surface", false), ("inside", false), ("inside", true) })
        {
            var radii = native.Particles(Still(Scene([Ball(twisted)], FromShape("Ball", pick, follow: true))), 1.0 / 60).Select(p => Math.Sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2])).ToArray();
            Require(radii.Length >= 64 && radii.All(radius => radius < 1.01) && (pick == "surface" ? radii.All(radius => radius > .94) : radii.Count(radius => radius < .7) is var inner && inner > radii.Length / 5 && inner < radii.Length / 2),
                $"{pick}: {radii.Length} particles between {radii.DefaultIfEmpty().Min()} and {radii.DefaultIfEmpty().Max()}.");
        }
        var word = native.Particles(Still(Scene(Word(), FromShape("Ball", "points", follow: true))), 1.0 / 60);
        Require(word.Length >= 64 && word.All(p => Math.Abs(p[0]) < 1.05 && Math.Abs(p[1]) < .2 && Math.Abs(p[2]) < .001) && word.Max(p => p[0]) > .7 && word.Min(p => p[0]) < -.7,
            $"text: {word.Length} particles on a flat word.");
        var file = native.Particles(Still(Scene(FromFile(), FromShape("Ball", "points", follow: true))), 1.0 / 60)
            .Select(p => Array.FindIndex(FilePoints, point => Enumerable.Range(0, 3).All(lane => Math.Abs(p[lane] - point[lane]) < .005))).ToArray();
        Require(file.Length >= 64 && file.Distinct().Order().SequenceEqual([0, 1, 2]), $"file: {file.Length} particles on the points {string.Join(", ", file.Distinct().Order())}.");
    }
}
