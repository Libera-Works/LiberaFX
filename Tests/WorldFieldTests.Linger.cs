using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// A Field that is too large to linger says so: on its card and in the Problems list when its numbers make it so at every place, and
// in the engine's log, once, when it is so while it plays.
internal static partial class WorldFieldTests
{
    private static void VerifyTooLargeToLinger(string libraryPath)
    {
        double[] box = [3, 3, 3], thin = [40, .5, .5];
        // name, shape, Radius, Half size, Growth, Linger, a hint on the card, a message while it plays
        foreach (var (name, shape, radius, half, growth, linger, hint, told) in new[]
                 {
                     ("a point of 15 m", 0, 15d, box, 0d, 1d, false, false), ("one of 15.9 m, at the origin", 0, 15.9, box, 0, 1, false, false),
                     ("one of 16 m", 0, 16, box, 0, 1, true, true), ("the same without Linger", 0, 16, box, 0, 0, false, false),
                     ("a box of 15 m", 1, 12, box, 0, 1, false, false), ("a box of 16 m", 1, 13, box, 0, 1, true, true),
                     ("a long, thin box", 1, 1, thin, 0, 1, false, false), ("a capsule", 2, 13, box, 0, 1, false, false),
                     ("a long capsule", 2, 15, new[] { 3d, 9, 3 }, 0, 1, true, true), ("a point that grows", 0, 10, box, 20, 1, false, true)
                 })
        {
            var graph = Gust(shape, radius, half, growth, linger);
            var layer = GraphLayers.Find(graph, GraphLayer.Field)!.ChildGraph!;
            var field = layer.Nodes.Single(node => node.Kind.Value == "WorldFieldPublishAttractor");
            var hints = FieldLingerHints.Of(layer).ToArray();
            Require(hint ? hints is [{ NodeId: var at }] && at == field.Id : hints.Length == 0, $"{name}: {hints.Length} hint(s) on the card.");
            foreach (var world in new[] { false, true })
            {
                var messages = Messages(graph, libraryPath, world);
                Require(told ? messages is [var text] && text.Contains("Libera.Wind and Radius " + radius) && text.Contains("set Linger to 0") : messages.Count == 0,
                    $"{name}, in a world {world}: {messages.Count} message(s) {string.Join(" | ", messages)}");
            }
        }

        var root = Gust(0, 20, box, 0, 1);
        var large = GraphLayers.Find(root, GraphLayer.Field)!.ChildGraph!;
        var group = Node("GraphGroup") with { ChildGraph = large };
        Require(FieldLingerHints.Of(new([group], [])).Single().NodeId == group.Id, "A group with such a Field has the hint.");
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(root);
        Require(workspace.EnterLayer(GraphLayer.Field), "The World Field graph opens.");
        Require(workspace.TypeProblems.Single(problem => problem.Message.Contains("40 × 40 × 40")).Node.HasDiagnostics, "The Problems list and the card say it, with the size.");
        foreach (var sample in ParticleSamples.Names)
            Require(Layers(ParticleSamples.Create(sample)).All(layer => !FieldLingerHints.Of(layer).Any()), sample + ": a Field is too large to linger.");

        static IEnumerable<GraphSnapshot> Layers(GraphSnapshot graph) =>
            graph.Nodes.Where(node => node.ChildGraph is not null).SelectMany(node => Layers(node.ChildGraph!)).Prepend(graph);
    }

    // #562: frames without an effect. The wind that an effect left ages in them until none is left, and the Fields of the last
    // advance are gone. Both stood still, so an effect that started much later was pushed by the wind of the one before.
    private static void VerifyWindAgesWithoutEffects(string libraryPath)
    {
        var library = NativeLibrary.Load(libraryPath);
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var world = 0ul;
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var graph = ParticleSamples.Create("FieldExplosion");
            var embers = graph.Nodes.Single(node => node.Name == "Embers").Id.ToByteArray(true);
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            Check(Export<CreateWorld>("libera_effect_world_create")(8, 0, out world));
            var advance = Export<AdvanceWorld>("libera_effect_world_advance");
            var passTime = Export<PassTime>("libera_effect_world_pass_time");
            bool Left(double delta)
            {
                Check(passTime(world, delta, out var left));
                return left != 0;
            }
            double Push(double centimetres)
            {
                var result = new LiberaFieldQueryResult();
                Check(Export<QueryFields>("libera_effect_world_query_fields")(world, ["Libera.Wind"], 1, 0, 0, [50, centimetres, 50], ref UnrealBasisRef(), ref result));
                return result.Force.Max(Math.Abs);
            }
            // The place of each particle after 60 frames: Gather, then a part of Blast, which lingers.
            double[] Play()
            {
                Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                try
                {
                    for (var step = 0; step <= 60; ++step)
                    {
                        var frames = new[] { new EffectFrame { Host = host, Time = step / 60d, Delta = step == 0 ? 0 : 1 / 60d } };
                        Check(advance(world, frames, 1, frames[0].Delta));
                        Check(frames[0].Result);
                    }
                    Check(Export<Count>("libera_spawnable_host_cpu_particle_count")(host, embers, out var alive));
                    Require(alive == 900, $"The embers are there ({alive}).");
                    var places = new double[alive * 3];
                    for (var index = 0u; index < alive; ++index)
                    {
                        Check(Export<Particle>("libera_spawnable_host_cpu_particle_at")(host, embers, index, memory));
                        for (var axis = 0; axis < 3; ++axis) places[index * 3 + axis] = CpuParticleSnapshotLayout.Lane(memory, axis);
                    }
                    return places;
                }
                finally { Export<Release>("libera_spawnable_host_release")(host); }
            }
            Require(!Left(1 / 60d), "A world without wind has nothing to age.");
            var first = Play();
            var blowing = Push(500);
            Require(Left(0), "The effect is gone and its wind is still there.");
            var still = Push(500);
            Require(still > .01 && still < blowing, $"The Blast is gone with its effect, its wind is not ({blowing} to {still}).");
            Require(Left(0) && Push(500) == still, "In a frame of 0 s (a paused game) no time passes.");
            Require(!Play().SequenceEqual(first), "An effect that starts in the wind is pushed by it.");
            var waited = 0;
            while (Left(1 / 60d)) Require(++waited < 60 * 60, "The wind ends.");
            Require(Push(500) == 0 && !Left(1 / 60d), "No wind is left, and it stays so.");
            Require(Play().SequenceEqual(first), "After the wind the effect plays as the first time.");
            Require(!Left(3600), "One very long frame ends the wind.");
            Require(Play().SequenceEqual(first), "And after a very long frame too.");
            Console.WriteLine($"Lingering wind of FieldExplosion without effects: gone after {waited / 60d:0.0} s.");
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            if (world != 0) Export<ReleaseWorld>("libera_effect_world_release")(world);
            NativeLibrary.Free(library);
        }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int PassTime(ulong world, double delta, out uint left);

    private static GraphSnapshot Gust(int shape, double radius, double[] half, double growth, double linger)
    {
        return Change(PreviewWind());
        GraphSnapshot Change(GraphSnapshot graph) => graph with
        {
            Nodes = graph.Nodes.Select(node => node.ChildGraph is { } child ? node with { ChildGraph = Change(child) }
                : node.Kind.Value != "WorldFieldPublishAttractor" ? node : node with
                {
                    Parameters = [.. node.Parameters!.Where(item => item.Id is not ("coreShape" or "radius" or "extent" or "growth" or "linger")),
                        Parameter("coreShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e12", shape), Parameter("radius", "float", radius),
                        Parameter("extent", "vector3", half), Parameter("growth", "float", growth), Parameter("linger", "float", linger)]
                }).ToArray()
        };
    }

    // Everything that the host tells the engine's log in a second, read after each frame as the engines do.
    private static List<string> Messages(GraphSnapshot graph, string libraryPath, bool inWorld)
    {
        var library = NativeLibrary.Load(libraryPath);
        var (host, world) = (0ul, 0ul);
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        try
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)));
            Check(Export<CreateHost>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out host));
            if (inWorld) Check(Export<CreateWorld>("libera_effect_world_create")(8, 0, out world));
            var told = new List<string>();
            var text = new byte[1024];
            for (var step = 0; step <= 60; ++step)
            {
                var delta = step == 0 ? 0 : 1 / 60d;
                if (inWorld)
                {
                    var frames = new[] { new EffectFrame { Host = host, Time = step / 60d, Delta = delta } };
                    Check(Export<AdvanceWorld>("libera_effect_world_advance")(world, frames, 1, delta));
                    Check(frames[0].Result);
                }
                else Check(Export<Advance>("libera_spawnable_host_advance")(host, step / 60d, delta));
                for (;;)
                {
                    Check(Export<NextMessage>("libera_spawnable_host_point_set_message")(host, text, (uint)text.Length, out var length));
                    if (length == 0) break;
                    told.Add(Encoding.UTF8.GetString(text, 0, (int)length));
                }
            }
            return told;
        }
        finally
        {
            if (world != 0) Export<ReleaseWorld>("libera_effect_world_release")(world);
            if (host != 0) Export<Release>("libera_spawnable_host_release")(host);
            NativeLibrary.Free(library);
        }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextMessage(ulong host, byte[] text, uint capacity, out uint length);
}
