using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Samples;

// #399 spray (docs/design/fluid-spray.md), for the checks of Core and the engines: "Water" is a Fluid 3D of 32³ cells in a box
// of 2 m whose source pours down into a pool; "Spray" are the points that its surface throws; "Drops" are GPU particles, two for
// each point, that keep the place and the velocity of their birth. Without `pour` the pool stands still and throws nothing.
public static partial class ParticleSamples
{
    public const string FluidSprayWater = "Water", FluidSprayPoints = "Spray", FluidSprayDrops = "Drops";
    public const int FluidSprayPerPoint = 2;

    public static GraphSnapshot FluidSpray(bool pour = true)
    {
        var fields = new Builder();
        var settings = Fluid3DPresets.Create(Fluid3DModel.Water, 32) with
        {
            DomainWidth = 2, DomainHeight = 2, DomainDepth = 2, PressureIterations = 30, SourceEnabled = pour, SourceY = .8f, SourceRadius = .2f, SourceVelocityY = -3
        };
        fields.Add("Fluid3D", FluidSprayWater, (GpuParticleEditorService.ParameterId, "gpuState",
            JsonSerializer.SerializeToElement(new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json)));
        var root = new Builder();
        var emission = ParticleEmission.Create(Guid.NewGuid(), 0, 0) with { ChildGraph = Emission(0, FluidSprayPoints, FluidSprayPerPoint) };
        root.AddChild("GpuParticle", FluidSprayDrops, new GraphSnapshot([emission], []),
            (GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(GpuFireworksState("drops", 8192, 0, $$"""
                let at = pointSetSample("{{FluidSprayPoints}}:vertex", floor(spawnIndex / {{FluidSprayPerPoint}}));
                let speed = pointSetRead("UV1", at);
                @Position = pointSetRead("Position", at);
                @Velocity = pointSetRead("Normal", at) * speed.x;
                @Lifetime = 100;
                @Size = float2(0.02, 0.02);
                @Color = pointSetRead("Color", at);
                """, """
                @Color = @Color;
                """), GpuParticleEditorService.Json)));
        var attributes = new Builder();
        var points = attributes.Add(PointSetTable.EventsKind, FluidSprayPoints, ("system", "string", FluidSprayWater),
            ("events", "string", PointSetTable.SprayEventsValue), ("amount", "float", 5000d), ("fromSpeed", "float", 1d));
        var output = attributes.Add(PointSetTable.OutputKind, "Point Set", ("name", "string", FluidSprayPoints));
        attributes.Wire(points, output, "model", "points");
        root.AddChild(GraphLayers.AttributeLayerKind, "Attribute Graph", attributes.Graph);
        var graph = GraphLayers.EnsureLocalField(root.Graph, out var local);
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == local.Id ? node with { ChildGraph = fields.Graph } : node).ToArray(),
            AutoDestroyWhenIdle = false
        };
    }
}
