using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Converter.Gpu;

namespace LiberaFx.Tests;

// #191: a Fluid 3D whose World force reads a World Field frame far over 4096 words. Crowd collects 1500 still CPU
// particles (tagged Libera.Crowd) in a row beside the 1 m box: 6000 words of points, packed before Pull, the
// Collect Libera Fields of the Core attractor at +x that the smoke reads as its World force. Every engine must
// upload the whole frame: Godot used to drop frames over 4096 words, and with them the pull.
internal static partial class WorldFieldTests
{
    internal const int LargeFrameCrowd = 1500;

    internal static GraphSnapshot LargeFrameFluid()
    {
        var crowd = System("Crowd", (spawn, output, nodes, edges) =>
        {
            // x = 1.1 + 0.0004 id (one row from 1.1 m to 1.7 m), y = z = 0.5: beside the box, level with its middle.
            var id = Node("CpuParticleId");
            var compose = Node("ScalarToVector3");
            var scale = Node("MultiplyVector3", Parameter("b", "vector3", new[] { .0004d, 0, 0 }));
            var place = Node("AddVector3", Parameter("b", "vector3", new[] { 1.1d, .5, .5 }));
            // They outlive the run (the default life is 1.5 s).
            var life = Node("Float", Parameter("value", "float", 1000d));
            nodes.AddRange([id, compose, scale, place, life]);
            edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "life");
            edges.AddRange([new(id.Id, compose.Id, "a", "value"), new(compose.Id, scale.Id, "a"), new(scale.Id, place.Id, "a"),
                new(place.Id, output.Id, "position"), new(life.Id, output.Id, "life")]);
        }, (_, _, _, _) => { }, burst: LargeFrameCrowd);
        crowd = crowd with
        {
            Parameters = [.. crowd.Parameters!.Where(parameter => parameter.Id != "capacity"), Parameter("capacity", "int", 2048)]
        };
        var crowdField = Field("WorldFieldCollectParticles", "Crowd", ["Libera.Crowd"], ("radius", .5d));
        crowdField = crowdField with
        {
            Parameters = [.. crowdField.Parameters!, Parameter("excludeSelf", "bool", false), Parameter("maxSources", "int", 2048)]
        };
        var core = Field("WorldFieldPublishAttractor", "Core", ["Libera.Attractor"], ("radius", 3d), ("strength", 3d));
        core = core with { Parameters = [.. core.Parameters!, Parameter("offset", "vector3", new[] { 1.5d, .5, .5 })] };
        var pull = Field("WorldFieldCollectFields", "Pull", ["Libera.Attractor"]);
        pull = pull with { Parameters = [.. pull.Parameters!, Parameter("excludeSelf", "bool", false)] };
        var settings = Fluid3DPresets.Create(Fluid3DModel.Smoke, 32) with
        {
            WorldForces = [new FluidWorldForce { Field = "Pull", Output = FluidWorldForceOutput.Force, Strength = 1 }]
        };
        var smoke = Node("Fluid3D") with
        {
            Name = "Smoke",
            Parameters = [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(
                new GpuEditorState { Fluid3D = settings }, GpuParticleEditorService.Json))]
        };
        var graph = WithField(WithField(WithField(new GraphSnapshot([crowd, LocalFieldTestGraphs.Container(smoke)], []), crowdField), core), pull);
        var container = GraphLayers.Find(graph, GraphLayer.Field)!;
        graph = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == container.Id
                ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Libera.Crowd"]) } : node).ToArray(),
            AutoDestroyWhenIdle = false
        };
        return OwnerPlaced(graph);
    }

    // Native: after 2.2 s of 1/30 s frames the packed frame still holds every crowd particle, and Pull comes after them.
    private static void LargeFrame()
    {
        var effect = RibbonTestGraphs.Direct(LargeFrameFluid());
        GraphValidator.ValidateDocument(effect);
        using (var gpu = JsonDocument.Parse(SpawnableGroupPackage.Compile(effect).RootGpuPrograms))
        {
            var volume = gpu.RootElement.GetProperty("fluid3DPrograms").EnumerateArray().Single();
            var table = WorldFieldTable.Extract(effect);
            Require(table.Find("Crowd") == 0 && table.Find("Pull") == 2 &&
                volume.GetProperty("worldFieldIndices").EnumerateArray().Single().GetInt32() == table.Find("Pull"),
                "The large-frame Fluid 3D reads Pull, packed after the Crowd points, as its World force.");
        }
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(effect));
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            Check(Export<CreateWorld>("libera_effect_world_create")(4, 0, out var world));
            try
            {
                var frames = new EffectFrame[1];
                for (var frame = 0; frame <= 66; ++frame)
                {
                    frames[0] = new EffectFrame { Host = host, Time = frame / 30.0, Delta = frame == 0 ? 0 : 1 / 30.0 };
                    Check(Export<AdvanceWorld>("libera_effect_world_advance")(world, frames, 1, frames.Max(entry => entry.Delta)));
                    Check(frames[0].Result);
                }
                var crowdId = effect.Nodes.Single(node => node.Name == "Crowd").Id.ToByteArray(true);
                Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, crowdId, out var alive));
                Require(alive == LargeFrameCrowd, $"Every crowd particle lives for the whole run ({alive}).");
                Check(gpuData(host, new byte[16], 0, null, 0, out var size));
                var words = new uint[size];
                Check(gpuData(host, new byte[16], 0, words, size, out _));
                // Field 2 (Pull): word 4 its attractor count, word 5 where they start.
                const int pullBase = 32 + 24 * 2;
                Require(size > 4096 && words[0] == 0x3146574Cu && words[1] == 3 && words[32 + 4] == LargeFrameCrowd &&
                    words[pullBase + 4] == 1 && words[pullBase + 5] > 4096,
                    $"The large-frame fixture packs all {LargeFrameCrowd} crowd particles, then Pull's attractor past word 4096 " +
                    $"({size} words, {(size > 36 ? words[36] : 0)} points, Pull at {(size > pullBase + 5 ? words[pullBase + 5] : 0)}).");
            }
            finally
            {
                Check(Export<ReleaseWorld>("libera_effect_world_release")(world));
                Check(release(host));
            }
        }
        finally { NativeLibrary.Free(library); }
    }
}
