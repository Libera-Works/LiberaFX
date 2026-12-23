using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Models.Commands;

namespace LiberaFx.Tests;

// #193 DirectSharedChains (docs/design/constraint-domain.md §11.2): the sample compiles, its card refuses a Field that is not
// there, the editor offers the Fields, and in the native effect world one effect hangs every lamp's chain: the hooks follow
// their lamps, the World Field sways them, and a lamp that goes takes its line with it in the same frame. How chains follow
// their points is checked in Core/tests/Constraints/ConstrainedPointsTests.cpp.
internal static class SharedChainsTests
{
    private const int Points = 9;
    private const double Spacing = .15;
    private static readonly double[][] Hooks = [[0, 3, 0], [2, 3.5, 1], [-2, 2.5, 2]];

    internal static void Run()
    {
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = ParticleSamples.SharedNames(ParticleSamples.SharedChainsName);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var graph = ParticleSamples.Create(ParticleSamples.SharedChainsName);
            GraphValidator.ValidateDocument(graph);
            Compile(graph);
            Editor(graph);
            Hang(library, graph);
            Owned(library, graph);
        }
        finally
        {
            SharedPointNames.Current = saved;
            NativeLibrary.Free(library);
        }
        Console.WriteLine("PASS shared chains: one effect hangs and sways every lamp's chain");
    }

    private static void Compile(GraphSnapshot graph)
    {
        var table = PointSetTable.Extract(graph);
        var links = table.Find(ParticleSamples.SharedChainsSet) ?? throw new InvalidOperationException("No Links Point Set.");
        Require(links is { Shared: not null, Constraint: { Field: ParticleSamples.SharedChainsField, FieldStrength: 1, InvMassColumn: 0 } },
            "The shared points are constrained, read InvMass and are pushed by Breeze.");
        Require(RootFlow.Build(graph) is { World: { Constraints: 1, FieldToConstraint: true, TopologyToConstraint: true }, Local.Constraints: 0 },
            "The overview shows the Constraint in World, with the Field's arrow.");
        _ = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Expect(() => SpawnableGroupPackage.Compile(WithField(graph, "Gale")), $"there is no ◇ Gale (has: {ParticleSamples.SharedChainsField})");
        Require(!SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(WithField(graph, "")))
            .SequenceEqual(SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph))), "The Field is part of the package.");
    }

    private static void Editor(GraphSnapshot graph)
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        Require(workspace.EnterLayer(GraphLayer.Attribute), "The Attribute Graph opens.");
        var card = workspace.Nodes.Single(node => node.Definition.TypeName == PointSetConstraintCompilation.Kind);
        var field = card.InlineParameters.Single(parameter => parameter.Id == "field");
        Require(field.StringChoice == ParticleSamples.SharedChainsField &&
                field.StringChoices.Select(choice => choice.Value).SequenceEqual(["", ParticleSamples.SharedChainsField]), "The card offers no Field and Breeze.");
    }

    private static void Hang(nint library, GraphSnapshot graph)
    {
        using var windy = new Scene(library, graph);
        using var calm = new Scene(library, WithField(graph, ""));
        foreach (var scene in new[] { windy, calm })
        {
            for (var lamp = 0; lamp < Hooks.Length; ++lamp) scene.Publish(lamp, Hooks[lamp]);
            scene.Advance(240);
        }
        for (var lamp = 0; lamp < Hooks.Length; ++lamp)
        {
            var chain = calm.Chain(lamp);
            Require(chain.Length == Points, $"Lamp {lamp} has a line of {Points} points, not {chain.Length}.");
            // Published straight down, so it hangs where it is: no Field, no motion.
            Require(chain.Select((point, at) => Distance(point, [Hooks[lamp][0], Hooks[lamp][1] - at * Spacing, Hooks[lamp][2]])).Max() < .02, $"Lamp {lamp}: the calm chain hangs straight down.");
            var swaying = windy.Chain(lamp);
            Require(Distance(swaying[0], Hooks[lamp]) < 1e-4, $"Lamp {lamp}: the hook stays on its lamp.");
            Require(Math.Abs(swaying[^1][0] - Hooks[lamp][0]) + Math.Abs(swaying[^1][2] - Hooks[lamp][2]) > .01, $"Lamp {lamp}: the Breeze moves the end.");
            for (var at = 1; at < Points; ++at)
                Require(Math.Abs(Distance(swaying[at], swaying[at - 1]) - Spacing) < .1 * Spacing, $"Lamp {lamp}: link {at} keeps its length.");
        }
        // One lamp moves: its hook follows in that frame. One goes: its line is gone in that frame.
        windy.Publish(0, [0, 3.2, 0]);
        windy.Remove(1);
        windy.Advance(1);
        Require(Distance(windy.Chain(0)[0], [0, 3.2, 0]) < 1e-4, "The hook follows its lamp at once.");
        Require(windy.Strips().Length == 2 && windy.Chain(1).Length == 0, "A lamp that goes takes its line with it at once.");
    }

    // #396: wherever its owner stands, and after it was moved and turned, each line is drawn from its lamp: the points are in
    // the world already, so nothing places them again.
    private static void Owned(nint library, GraphSnapshot graph)
    {
        double[] start = [0, 0, 1, 40, 0, 1, 0, 2, -1, 0, 0, -30], moved = [0, -1, 0, 55, 1, 0, 0, 7, 0, 0, 1, -12];
        foreach (var (owner, off) in Off(graph))
            Require(off < 1e-3, $"A chain is drawn {off:0.###} m from its lamp {(owner == start ? "at the start" : "after its owner was moved and turned")}.");
        // The check sees it: with the owner's matrix on the Draw Matrix they go away from the lamps with the owner.
        var node = FinishFixtures.Node(OwnerMatrixLowering.KindName);
        var draw = graph.Nodes.Single(item => DirectDrawSchema.IsNode(item.Kind));
        Require(Off(graph with { Nodes = [.. graph.Nodes, node], Connections = [.. graph.Connections, new(node.Id, draw.Id, "drawMatrix", "value")] })[^1].Off > 1,
            "Chains placed by their owner must be away from their lamps.");

        // How far the worst line is drawn from its lamp.
        (double[] Owner, double Off)[] Off(GraphSnapshot effect)
        {
            using var scene = new Scene(library, effect);
            scene.Own(start);
            for (var lamp = 0; lamp < Hooks.Length; ++lamp) scene.Publish(lamp, Hooks[lamp]);
            return new[] { start, moved }.Select(owner =>
            {
                scene.Own(owner);
                scene.Advance(30);
                var tops = scene.DrawnTops();
                Require(tops.Length == Hooks.Length, $"{tops.Length} lines are drawn.");
                return (owner, Hooks.Max(hook => tops.Min(top => Distance(top, hook))));
            }).ToArray();
        }
    }

    // One effect in a shared effect world; the lamps publish in Libera's own axes and metres, from the hook down.
    private sealed class Scene : IDisposable
    {
        private readonly ulong _world, _host;
        private readonly uint _lines;
        private readonly WorldAdvance _advance;
        private readonly SetSharedPoints _publish;
        private readonly RemovePublisher _remove;
        private readonly Freeze _freeze;
        private readonly Release _release;
        private readonly WorldRelease _worldRelease;
        private readonly SetOwner _own;
        private readonly RootValue _value;
        private readonly GetOrigin _origin;
        private const int NodeNotFound = 8;
        private readonly Guid[] _drawRows;
        private int _frame;

        public Scene(nint library, GraphSnapshot graph)
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var package = SpawnableGroupPackage.Compile(graph);
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            using (var scene = System.Text.Json.JsonDocument.Parse(package.RootRenderConfiguration))
            {
                var ribbon = scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Single(node => node.TryGetProperty("ribbon", out _));
                _drawRows = ribbon.GetProperty("drawMatrixRowNodeIds") is { ValueKind: System.Text.Json.JsonValueKind.Array } rows
                    ? [.. rows.EnumerateArray().Select(row => row.GetGuid())] : [];
            }
            // The Constraint's own links are ◆ Chains joined over the set: the lines the ribbon draws.
            var sets = PointSetTable.Extract(graph).Sets;
            _lines = (uint)sets.Select((set, index) => (set, index))
                .Single(item => item.set.Name == CpuParticleCompilation.ConstraintPointSetName(ParticleSamples.SharedChainsTopology, 0)).index;
            _own = Export<SetOwner>("libera_spawnable_host_set_owner_matrix");
            _origin = Export<GetOrigin>("libera_spawnable_host_get_origin");
            _value = Export<RootValue>("libera_spawnable_host_root_value");
            _advance = Export<WorldAdvance>("libera_effect_world_advance");
            _publish = Export<SetSharedPoints>("libera_effect_world_set_shared_points");
            _remove = Export<RemovePublisher>("libera_effect_world_remove_shared_point_publisher");
            _freeze = Export<Freeze>("libera_spawnable_host_point_set_freeze");
            _release = Export<Release>("libera_spawnable_host_release");
            _worldRelease = Export<WorldRelease>("libera_effect_world_release");
            Check(Export<WorldCreate>("libera_effect_world_create")(4, 0, out _world));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 8, 64 * 1024 * 1024, 1024, 10000, out _host));
        }

        public void Publish(int lamp, double[] hook)
        {
            var positions = Enumerable.Range(0, Points).SelectMany(at => new[] { hook[0], hook[1] - at * Spacing, hook[2] }).ToArray();
            var ids = Enumerable.Range(1, Points).Select(at => (ulong)at).ToArray();
            var mass = Enumerable.Range(0, Points).SelectMany(at => new[] { at == 0 ? 0f : 1f, 0, 0, 0 }).ToArray();
            var basis = new Basis { AxisX = 1, AxisY = 2, AxisZ = 3, UnitsPerMetre = 1 };
            Check(_publish(_world, (ulong)lamp + 1, ParticleSamples.SharedChainsPoints, positions, ids, Points,
                [PointSetConstraintCompilation.InvMassColumn], 1, mass, ref basis));
        }

        public void Remove(int lamp) => Check(_remove(_world, (ulong)lamp + 1));

        public void Advance(int frames)
        {
            for (; frames > 0; --frames)
            {
                var items = new[] { new Frame { Host = _host, Time = _frame++ / 60.0, Delta = 1 / 60.0 } };
                Check(_advance(_world, items, 1, items.Max(entry => entry.Delta)));
                Check(items[0].Result);
            }
        }

        // The lines of ◆ Chains, each from its hook to its end.
        public double[][][] Strips()
        {
            var values = new float[4096];
            var indices = new uint[4096];
            Check(_freeze(_host, _lines, values, (ulong)values.Length, out _, indices, (ulong)indices.Length, out var count, out var primitive));
            Require(primitive == 1, "◆ Chains is made of lines.");
            var strips = new List<List<uint>>();
            for (var at = 0; at + 1 < (int)count; at += 2)
                if (strips.Count > 0 && strips[^1][^1] == indices[at]) strips[^1].Add(indices[at + 1]);
                else strips.Add([indices[at], indices[at + 1]]);
            return strips.Select(strip => strip.Select(point => new double[] { values[point * 12], values[point * 12 + 1], values[point * 12 + 2] }).ToArray()).ToArray();
        }

        // An effect that reads nothing of its owner says so (node not found) and stands at the world's origin.
        public void Own(double[] rows)
        {
            if (_own(_host, rows) is var result && result != NodeNotFound) Check(result);
        }

        // The first point of each line where an engine draws it: the Direct Draw's Draw Matrix, counted from the effect's origin.
        public double[][] DrawnTops()
        {
            var origin = new double[3];
            Check(_origin(_host, origin, null, out _));
            // A draw without a Draw Matrix has no rows: the points are where they are.
            double[][] rows = _drawRows.Length == 0 ? [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0]] : [.. _drawRows.Take(3).Select(id =>
            {
                Check(_value(_host, id.ToByteArray(true), out var value));
                return new[] { value.X, value.Y, value.Z, value.W };
            })];
            return Strips().Select(strip => rows.Select((row, axis) =>
                row[0] * strip[0][0] + row[1] * strip[0][1] + row[2] * strip[0][2] + row[3] + origin[axis]).ToArray()).ToArray();
        }

        // Lamp `lamp`'s line: the one that starts at its hook (it may have moved by a little).
        public double[][] Chain(int lamp) => Strips().SingleOrDefault(strip => Distance(strip[0], Hooks[lamp]) < .5) ?? [];

        public void Dispose()
        {
            _release(_host);
            _worldRelease(_world);
        }
    }

    private static void Check(int result) => Require(result == 0, "Native shared chains operation failed: " + result);

    [StructLayout(LayoutKind.Sequential)] private struct Basis { public int AxisX, AxisY, AxisZ; public double UnitsPerMetre; }
    [StructLayout(LayoutKind.Sequential, Pack = 8)] private struct HostValue { public double X, Y, Z, W; public uint Width, Reserved; }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] rows);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GetOrigin(ulong host, [Out] double[] effect, [Out] double[]? hostPosition, out uint isFixed);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RootValue(ulong host, byte[] node, out HostValue value);
    [StructLayout(LayoutKind.Sequential)] private struct Frame { public ulong Host; public double Time, Delta; public int Result; public uint Reserved; }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldCreate(uint effects, ulong workerThreads, out ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldAdvance(ulong world, [In, Out] Frame[] frames, uint count, double worldDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldRelease(ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSharedPoints(ulong world, ulong publisher,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] positions, ulong[] ids, uint count,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] attributes, uint attributeCount, float[] values,
        ref Basis basis);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RemovePublisher(ulong world, ulong publisher);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Freeze(ulong host, uint index, float[]? points, ulong pointCapacity,
        out ulong pointFloats, uint[]? indices, ulong indexCapacity, out ulong indexCount, out uint primitive);

    private static double Distance(double[] a, double[] b) => Math.Sqrt(a.Zip(b, (x, y) => (x - y) * (x - y)).Sum());

    private static GraphSnapshot WithField(GraphSnapshot graph, string field) => graph with
    {
        Nodes = graph.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = node.ChildGraph.Nodes.Select(card => card.Kind.Value != PointSetConstraintCompilation.Kind ? card : card with
                {
                    Parameters = card.Parameters!.Select(item => item.Id == "field" ? item with { Value = System.Text.Json.JsonSerializer.SerializeToElement(field) } : item).ToArray()
                }).ToArray()
            }
        }).ToArray()
    };

    private static void Expect(Action action, string text)
    {
        try { action(); }
        catch (InvalidDataException problem) when (problem.Message.Contains(text, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Expected an error with '{text}'.");
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
