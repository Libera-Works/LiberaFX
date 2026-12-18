using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

public static partial class ParticleSamples
{
    private static GraphSnapshot Metaball(string name)
    {
        var root = new Builder();
        if (name == "GpuMetaball")
        {
            var program = GpuSamples.CreateEmitter(32);
            var spawn = GpuDsl.Compile("""
                @Position = emitterPosition;
                @Velocity = float3(0, 0, 0);
                @Lifetime = 4;
                @Size = float2(2, 2);
                @Color = float4(0.1, 0.65, 1, 1);
                """, "spawn", KernelStage.Spawn);
            var update = GpuDsl.Compile("""
                @Position += float3(sin(time) * 0.08, 0.04, cos(time) * 0.08) * dt;
                """, "update", KernelStage.Update);
            program = program with
            {
                Id = "metaballCloud", SpawnRate = 8, Kernels = [spawn, update],
                Flow = program.Flow.Select(step => step.Kind == FlowKind.Spawn
                    ? step with { SpawnShape = new() { Kind = GpuSpawnShapeKind.Sphere, Radius = 0.35 } }
                    : step.Kind == FlowKind.RenderSprite ? step with { Resource = null } : step).ToList()
            };
            var render = program.Flow.Single(step => step.Kind == FlowKind.RenderSprite);
            var state = new GpuEditorState
            {
                Program = program,
                RendererSettings = new() { [render.Id] = new(Renderer: GpuSpriteRenderer.Metaball) }
            };
            root.Add("GpuParticle", "Fusing GPU droplets", (GpuParticleEditorService.ParameterId, "gpuState",
                JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)));
        }
        else
        {
            var renderer = new Builder();
            var renderGraph = new Builder();
            var kind = GraphNodeDefinition.All.Single(d => d.TypeName == "CpuParticleMetaballRenderer").Kind;
            var defaults = RenderGraphSchema.CreateDefault(kind);
            var radius = renderGraph.Add("Float", "Influence radius (metres)", ("value", "float", 0.65));
            var output = defaults.Nodes.Single(n => n.Kind.Value == RenderGraphSchema.OutputKind);
            var graph = defaults with
            {
                Nodes = [.. defaults.Nodes, .. renderGraph.Graph.Nodes],
                Connections = [.. defaults.Connections, new(radius, output.Id, "radius")]
            };
            renderer.AddChild("CpuParticleMetaballRenderer", name == "DirectMetaball" ? "Direct Metaball Renderer" : "CPU Metaball Renderer",
                graph, ("voxelSize", "float", 0.04));
            if (name == "DirectMetaball") root.AddChild("DirectDraw", "One procedural surface", renderer.Graph);
            else
            {
                GraphSnapshot Stage(bool initial)
                {
                    var stage = new Builder();
                    var entry = stage.Add("CpuParticleStageEvent", initial ? "Birth" : "Update");
                    var id = stage.Add("CpuParticleId", "Stable particle ID");
                    var centered = stage.Add("Subtract", "Centre three droplets", ("b", "float", 2d));
                    stage.Wire(id, centered, "a", "value");
                    var age = stage.Add("CpuParticleAge", "Age");
                    var wave = stage.Add("Sin", "Merge and separate");
                    stage.Wire(age, wave, "a", "value");
                    var amplitude = stage.Add("Multiply", "Motion amplitude", ("b", "float", 0.35));
                    stage.Wire(wave, amplitude, "a", "value");
                    var spacing = stage.Add("Add", "Droplet spacing", ("b", "float", 0.55));
                    stage.Wire(amplitude, spacing, "a");
                    var x = stage.Add("Multiply", "Signed offset");
                    stage.Wire(centered, x, "a"); stage.Wire(spacing, x, "b");
                    var splat = stage.Add("ScalarToVector3", "Offset vector"); stage.Wire(x, splat, "a");
                    var axis = stage.Add("MultiplyVector3", "Along X", ("b", "vector3", new double[] { 1, 0, 0 }));
                    stage.Wire(splat, axis, "a");
                    var emitter = stage.Add("CpuParticleEmitterInput", "Emitter transform");
                    var placed = stage.Add("TransformPoint", "Place droplets");
                    stage.Wire(axis, placed, "point"); stage.Wire(emitter, placed, "matrix", "matrix");
                    var result = stage.Add("CpuParticleAttributesOutput", "Particle output");
                    stage.Wire(entry, result, "signal", "then"); stage.Wire(placed, result, "position", "value");
                    if (initial)
                    {
                        var life = stage.Add("Float", "Long-lived droplets", ("value", "float", 600d));
                        var color = stage.Add("Color", "Surface colour", ("value", "color", new double[] { .1, .65, 1, 1 }));
                        stage.Wire(life, result, "life"); stage.Wire(color, result, "color");
                    }
                    return stage.Graph;
                }
                var particle = renderer.Graph;
                var stages = new Builder();
                stages.AddChild("CpuParticleSpawn", "Spawn", Stage(true));
                stages.AddChild("CpuParticleUpdate", "Update", Stage(false));
                root.AddChild("CpuParticle", "Three merging droplets", particle with { Nodes = [.. stages.Graph.Nodes, .. particle.Nodes] },
                    ("capacity", "int", 3), ("burst", "int", 3), ("rate", "float", 0d));
            }
        }
        root.Comment(name + " · Y-up / metres · no imported assets\n" +
            "Open the Metaball Renderer Render Graph to edit radius, weight and colour.\n" +
            "CPU: three droplets merge/separate; GPU: 32 droplets fill gradually; Direct: one surface.\n" +
            "メタボールの融合面。Render Graph の半径・重み・色を編集できます。60 FPS / 0–600 frames.");
        return root.Graph with { AutoDestroyWhenIdle = false };
    }
}
