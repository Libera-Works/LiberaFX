using System.Runtime.InteropServices;
using System.Text;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;

namespace LiberaFx.Tests;

internal static partial class WorldFieldTests
{
    /// <summary>#377: placed effects with a Local Derived Field. Every copy's nodes have ids of their own (hashed from the Effect
    /// node's), so every Derived Field has its own number, at any depth. Two copies of one effect are refused for their Field's name
    /// (effect-node.md, Limits), with that message; two effects with different names compile. A project file that has one id twice,
    /// at any depth, is refused with a message when it is loaded.</summary>
    private static void PlacedDerivedFields()
    {
        static EffectNodeAssets.LoadedEffect Trail(string name) => new(Path.GetFullPath(name + ".lfxproj"), Reader("Leaf",
            WithLocal(new GraphSnapshot([], []), [], [Kind("WorldFieldDerived", name, ("system", "Leaf"), ("radius", .5))]), name,
            ("inside", null), ("distance", null), ("along", null), ("count", null)), "1", []);
        // Two parents of one effect each as one: the first one's Sequence starts the other's.
        static GraphSnapshot Both(GraphSnapshot a, GraphSnapshot b)
        {
            Guid Id(GraphSnapshot graph, string kind) => graph.Nodes.Single(node => node.Kind.Value == kind).Id;
            var start = Id(b, "OnStart");
            return a with
            {
                Nodes = [.. a.Nodes, .. b.Nodes.Where(node => node.Id != start)],
                Connections = [.. a.Connections, .. b.Connections.Select(edge => edge.SourceNodeId == start
                    ? edge with { SourceNodeId = Id(a, "Sequence"), SourcePortId = "then_1" } : edge)]
            };
        }
        var trail = Trail("Trail");
        var two = EffectNodePlayTests.Parent(trail, [[0, 0, 0], [5, 0, 0]]);
        var deep = EffectNodePlayTests.Parent(new(Path.GetFullPath("middle.lfxproj"), two, "1", []), [[0, 0, 0], [5, 0, 0]]);
        foreach (var (what, graph, copies) in new[] { ("two copies", two, 2), ("two copies of an effect with two", deep, 4), ("one beside an effect with two", Both(EffectNodePlayTests.Parent(new(Path.GetFullPath("middle.lfxproj"), two, "1", [])), EffectNodePlayTests.Parent(trail)), 3) })
        {
            Require(WorldFieldTable.DerivedNumbers(graph).Values.Order().SequenceEqual(Enumerable.Range(0, copies)), $"Derived Fields, {what}: each has its own number.");
            Expect(() => SpawnableGroupPackage.Compile(graph), "Two Field nodes are named 'Trail'");
        }
        // Nested once: only the innermost effect needs the owner's place.
        Require(SpawnableGroupPackage.Compile(EffectNodePlayTests.Parent(new(Path.GetFullPath("middle.lfxproj"), EffectNodePlayTests.Parent(trail), "1", []))).Templates.Count > 1,
            "An effect with a Derived Field compiles in an effect that is placed itself.");
        var different = Both(EffectNodePlayTests.Parent(trail), EffectNodePlayTests.Parent(Trail("Wake")));
        Require(WorldFieldTable.DerivedNumbers(different).Values.Order().SequenceEqual([0, 1]) && SpawnableGroupPackage.Compile(different).Templates.Count > 1,
            "Two placed effects with Derived Fields of different names compile.");
        var copy = two.Nodes.First(node => node.Kind == GraphNodeKind.SpawnableGroup);
        var pasted = two with { Nodes = [.. two.Nodes, copy with { Id = Guid.NewGuid() }] }; // by hand: a new node around the same inner ids
        Expect(() => GraphValidator.ValidateDocument(pasted), "invalid graph node");
    }

    /// <summary>#377: a placed effect with a World Field graph has a Field table of its own. Every scope of it carries the bytes that
    /// it has when the effect is compiled alone: the same rows, reads by the same numbers, Local Fields as many scopes up. The
    /// parent and the copies use the same Field names. (Made by hand: an Effect node still refuses the file.)</summary>
    private static void PlacedFieldTables()
    {
        // Root: World Field Push, Local Field Swirl and a system that Trail follows; the group in it reads its own Boom and Swirl.
        static GraphSnapshot Effect()
        {
            var graph = ScopedDocument();
            graph = WithField(graph, Field("WorldFieldPublishAttractor", "Push", ["Placed.Push"], ("radius", 3d)));
            graph = WithField(graph, Kind("WorldFieldDerived", "Trail", ("system", "Leaf"), ("radius", .5)));
            var child = graph.Nodes.Single(node => node.Name == "Child").Id;
            graph = AddTo(graph, child, ReaderSystem("ChildPush", "Push"));
            return graph with { Nodes = [.. graph.Nodes, ReaderSystem("RootTrail", "Trail")] };
        }
        static GraphSnapshot With(GraphSnapshot parent, IReadOnlyList<GraphSnapshot> effects, Func<int, string> revision)
        {
            var next = 0;
            return parent with
            {
                Nodes = parent.Nodes.Select(node => EffectNodeSchema.Read(node) is not { } link ? node : EffectNodeSchema.WithLink(node, link with { Revision = revision(next) }) with
                {
                    ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, .. effects[next].Nodes], Connections = [.. node.ChildGraph.Connections, .. effects[next++].Connections] }
                }).ToArray()
            };
        }
        // A Derived Field's internal tag has the number that it has in the whole effect.
        static byte[] Numbered(byte[] program, int number) => Encoding.Latin1.GetBytes(
            Encoding.Latin1.GetString(program).Replace(WorldFieldTable.DerivedTag(0), WorldFieldTable.DerivedTag(number), StringComparison.Ordinal));

        // In a parent an unconnected Draw Matrix is the world's origin: a 1 and the ids of its four rows, where alone there is a 0.
        static void Same(byte[] placed, byte[] alone, string what)
        {
            const int Rows = 4 * 16;
            var (at, from) = (0, 0);
            while (true)
            {
                var same = placed.AsSpan(at).CommonPrefixLength(alone.AsSpan(from));
                (at, from) = (at + same, from + same);
                if (at == placed.Length && from == alone.Length) return;
                Require(at + Rows < placed.Length && from < alone.Length && placed[at] == 1 && alone[from] == 0,
                    $"{what} ({placed.Length} bytes, alone {alone.Length}, the same up to {at}).");
                (at, from) = (at + 1 + Rows, from + 1);
            }
        }

        var empty = new EffectNodeAssets.LoadedEffect(Path.GetFullPath("placed.lfxproj"), new GraphSnapshot([], []), "1", []);
        var effects = new[] { Effect(), Effect() };
        var parent = With(EffectNodePlayTests.Parent(empty, [[0, 0, 0], [5, 0, 0]]), effects, index => $"{index}");
        parent = WithField(parent, Field("WorldFieldPublishAttractor", "First", ["Parent.First"]));
        parent = WithField(parent, Field("WorldFieldPublishAttractor", "Push", ["Parent.Push"], ("radius", 7d)));
        parent = parent with { Nodes = [.. parent.Nodes, ReaderSystem("ParentLeaf", "Push")] };
        // The same one level deeper: the parent is placed itself.
        var deep = With(EffectNodePlayTests.Parent(empty), [parent], _ => "deep");
        foreach (var (where, graph) in new[] { ("in the parent", parent), ("in a placed parent", deep) })
        {
            var package = SpawnableGroupPackage.Compile(graph);
            for (var index = 0; index < effects.Length; index++)
            {
                var alone = SpawnableGroupPackage.Compile(effects[index]);
                var node = parent.Nodes.Where(EffectNodeSchema.IsEffect).ElementAt(index).Id;
                Same(package.Templates.Single(item => item.ContainerId == node).CpuPrograms, Numbered(alone.CpuPrograms, index), $"Copy {index} {where}: its root has the CPU program that it has alone");
                Require(alone.Templates.Count == 2, "The effect has two groups.");
                foreach (var group in alone.Templates)
                    Same(package.Templates.Single(item => item.ContainerId == group.ContainerId).CpuPrograms, Numbered(group.CpuPrograms, index), $"Copy {index} {where}: each of its groups has the CPU program that it has alone");
            }
            Require(WorldFieldTable.DerivedNumbers(graph).Values.Order().SequenceEqual([0, 1]), $"Two copies {where}: each Derived Field has its own number.");
        }
        var parentAlone = SpawnableGroupPackage.Compile(parent with { Nodes = parent.Nodes.Where(node => node.ChildGraph is null || !EffectNodeSchema.IsEffect(node)).ToArray(),
            Connections = parent.Connections.Where(edge => !parent.Nodes.Any(node => EffectNodeSchema.IsEffect(node) && (node.Id == edge.SourceNodeId || node.Id == edge.TargetNodeId))).ToArray() });
        Same(SpawnableGroupPackage.Compile(parent).CpuPrograms, parentAlone.CpuPrograms, "The parent's own table has none of the placed effects' rows");

        // Copies of one file and revision still share one body, with the table that belongs to it.
        static GraphSnapshot Simple() => Reader("Leaf", WithField(new GraphSnapshot([], []), Field("WorldFieldPublishAttractor", "Push", ["Placed.Push"])), "Push",
            ("inside", null), ("distance", null), ("influence", null), ("count", null));
        var same = SpawnableGroupPackage.Compile(With(EffectNodePlayTests.Parent(empty, [[0, 0, 0], [5, 0, 0]]), [Simple(), Simple()], _ => "same"));
        Require(same.Templates.Count == 2 && ReferenceEquals(same.Templates[0].CpuPrograms, same.Templates[1].CpuPrograms) || same.Templates[0].CpuPrograms.SequenceEqual(same.Templates[1].CpuPrograms),
            "Two copies of one file share a body.");

        // A name belongs to one effect: a placed effect does not see the parent's Field.
        var stray = Simple() with { Nodes = [.. Simple().Nodes, ReaderSystem("Stray", "First")] };
        Expect(() => SpawnableGroupPackage.Compile(WithField(With(EffectNodePlayTests.Parent(empty), [stray], _ => "stray"),
            Field("WorldFieldPublishAttractor", "First", ["Parent.First"]))), "reads Field 'First', which is not in this effect's World Field graph");
    }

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
        var effect = sample with
        {
            Nodes = sample.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = tagged } : node).ToArray()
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
                    Check(Export<AdvanceWorld>("libera_effect_world_advance")(world, frames, 2, step == 0 ? 0 : .1));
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
