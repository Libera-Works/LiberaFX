using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    /// <summary>#377: another effect finds the tagged Point Set of a placed effect where the node's Matrix puts it.</summary>
    private static void PlacedPointSet()
    {
        var sample = ParticleSamples.Create("CpuMeshSurface");
        var layer = sample.Nodes.Single(node => node.Kind == GraphLayers.AttributeKind);
        var tagged = layer.ChildGraph! with
        {
            // The tag that the Crystal collects.
            Nodes = layer.ChildGraph.Nodes.Select(node => node.Kind.Value == PointSetTable.OutputKind ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Ki"]) } : node).ToArray()
        };
        // The system publishes too, under a tag that nobody collects: Core skips an effect that has only a tagged Point Set.
        var effect = sample with
        {
            Nodes = sample.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = tagged } :
                node.Kind.Value == "CpuParticle" ? node with { Parameters = GraphLayers.WithTags([.. node.Parameters ?? [], Parameter(WorldFieldTable.WriteParameter, "bool", true)], ["Other"]) } : node).ToArray()
        };
        var file = new EffectNodeAssets.LoadedEffect(Path.GetFullPath("placed.lfxproj"), effect, "1", []);
        var here = Seen(effect, [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]);
        var moved = Seen(effect, [1, 0, 0, 3, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1]);
        var placed = Seen(EffectNodePlayTests.Parent(file, [[3, 0, 1]]), null);
        Require(Math.Abs(here[2] - moved[2]) > 0.5, $"The Crystal sees where the Point Set stands ({string.Join(", ", here)}; {string.Join(", ", moved)}; {string.Join(", ", placed)}).");
        Require(moved.Zip(placed).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5),
            $"A tagged Point Set follows the Matrix of its Effect node: ({string.Join(", ", placed)}), and with its owner there ({string.Join(", ", moved)}).");
        // Two of them are two sources: the far one changes nothing.
        var two = Seen(EffectNodePlayTests.Parent(file, [[-30, 0, 0], [3, 0, 1]]), null);
        Require(placed.Zip(two).All(pair => Math.Abs(pair.First - pair.Second) < 1e-5), $"Each of two copies publishes its Point Set at its own place ({string.Join(", ", two)}).");

        // What the Crystal at the world origin reads: influence, inside, the distance of the nearest point, their number.
        static double[] Seen(GraphSnapshot publisher, double[]? owner)
        {
            var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            ulong Host(GraphSnapshot graph)
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                return host;
            }
            var crystal = Crystal();
            var frames = new EffectFrame[] { new() { Host = Host(RibbonTestGraphs.Direct(crystal)) }, new() { Host = Host(publisher) } };
            Check(Export<CreateWorld>("libera_effect_world_create")(4, 0, out var world));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                if (owner is not null) Check(Export<SetOwner>("libera_spawnable_host_set_owner_matrix")(frames[1].Host, owner));
                for (var step = 0; step < 3; step++)
                {
                    for (var index = 0; index < 2; index++) (frames[index].Time, frames[index].Delta) = (step * .1, step == 0 ? 0 : .1);
                    Check(Export<AdvanceWorld>("libera_effect_world_advance")(world, frames, 2));
                    Check(frames[0].Result);
                    Check(frames[1].Result);
                }
                Check(Export<Particle>("libera_spawnable_host_cpu_particle_at")(frames[0].Host, crystal.Nodes.Single(node => node.Name == "Crystal").Id.ToByteArray(true), 0, memory));
                return [.. Enumerable.Range(0, 4).Select(lane => (double)CpuParticleSnapshotLayout.Lane(memory, 3 + lane))];
            }
            finally
            {
                Marshal.FreeHGlobal(memory);
                foreach (var frame in frames) Check(Export<Release>("libera_spawnable_host_release")(frame.Host));
                Check(Export<ReleaseWorld>("libera_effect_world_release")(world));
                NativeLibrary.Free(library);
            }
        }
    }
}
