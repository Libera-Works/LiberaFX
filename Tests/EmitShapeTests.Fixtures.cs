using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Tests;

internal static partial class EmitShapeTests
{
    /// <summary>
    /// Engine fixtures (#192): particles that stand where Emit from Shape puts them on a sphere of radius 1, from its surface
    /// (a Point Set) and from its inside (the formula). emit-shape-*.lfxp: CPU particles of the system in emit-shape.node.txt;
    /// gpu-emit-shape-*.lfxp: 64 GPU particles of a Spawn step with that shape. Read by emit_from_shape_smoke.gd.
    /// </summary>
    public static void WriteFixtures(string directory)
    {
        foreach (var (name, pick) in new[] { ("surface", "surface"), ("inside", "inside") })
        {
            var ball = Shape("Sphere", "Ball", ShapeCards.WithRadius(ShapeCards.Recipe("Sphere"), 1));
            var cpu = Still(Scene([ball], FromShape("Ball", pick, follow: true)));
            File.WriteAllBytes(Path.Combine(directory, $"emit-shape-{name}.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(cpu)));
            File.WriteAllText(Path.Combine(directory, "emit-shape.node.txt"), cpu.Nodes.Single(node => node.Kind.Value == "CpuParticle").Id.ToString("D"));
            var gpu = PointSetGpuTests.Graph("""
                @Position = float3(0, 0, 0);
                @Velocity = float3(0, 0, 0);
                @Lifetime = 100;
                @Size = float2(1, 1);
                @Color = float4(1, 1, 1, 1);
                """);
            gpu = gpu with
            {
                Nodes = [.. gpu.Nodes.Select(node =>
                {
                    if (node.Kind == GraphLayers.AttributeKind) return node with { ChildGraph = new([ball], []) };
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
        }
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
        var ball = Shape("Sphere", "Ball", ShapeCards.WithRadius(ShapeCards.Recipe("Sphere"), 1));
        foreach (var pick in new[] { "surface", "inside" })
        {
            var radii = native.Particles(Still(Scene([ball], FromShape("Ball", pick, follow: true))), 1.0 / 60).Select(p => Math.Sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2])).ToArray();
            Require(radii.Length >= 64 && radii.All(radius => radius < 1.01) && (pick == "surface" ? radii.All(radius => radius > .94) : radii.Count(radius => radius < .7) is var inner && inner > radii.Length / 5 && inner < radii.Length / 2),
                $"{pick}: {radii.Length} particles between {radii.DefaultIfEmpty().Min()} and {radii.DefaultIfEmpty().Max()}.");
        }
    }
}
