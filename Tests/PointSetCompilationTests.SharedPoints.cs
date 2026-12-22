using System.Runtime.InteropServices;
using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Dependencies;

// #201 Shared Point Sets (docs/design/shared-point-sets.md): the registry, External Points reading a shared name
// (kind 12 in the table, columns for its attributes and Alive), the dependency edge and checks, and the native effect
// world handing one effect the candles of two chandeliers.
internal static partial class PointSetCompilationTests
{
    private static readonly Guid CandlesA = new("20100000-0000-0000-0000-00000000000a");
    private static readonly Guid CandlesB = new("20100000-0000-0000-0000-00000000000b");
    private static readonly Guid CastleCandles = new("20100000-0000-0000-0000-0000000000c0");

    private static void SharedPoints(GraphSnapshot curveGraph, Guid splineId, Guid system, nint library)
    {
        IReadOnlyList<SharedPointAttribute> flame = [new("Flame", "Float")];
        var names = new SharedPointName[]
        {
            new(CandlesA, "SM_Chandelier_A/Candles", flame), new(CandlesB, "SM_Chandelier_B/Candles", flame),
            new(CastleCandles, "Castle/Candles", flame, [CandlesA, CandlesB])
        };
        var saved = SharedPointNames.Current;
        SharedPointNames.Current = names;
        try
        {
            Registry(names);
            var graph = Shared(curveGraph, splineId, CastleCandles, "Castle/Candles");
            var set = PointSetTable.Extract(graph).Sets.Single();
            Require(set.Shared is { Name: "Castle/Candles" } shared &&
                    shared.Names.SequenceEqual(["SM_Chandelier_A/Candles", "SM_Chandelier_B/Candles"]) &&
                    shared.Columns.SequenceEqual([("Flame", 0, 0), (SharedPointNames.AliveAttribute, 1, 0)]),
                "A group reads its names, with a column for Flame and one for Alive.");
            Require(PointSetTable.Extract(graph).Columns.Select(column => column.Name).SequenceEqual(["Flame", "Alive"]),
                "Flame and Alive are user columns of the scope (Read Point Attribute reads them by name).");

            // Renamed in the registry: the id still finds it; a missing id falls back to the name the card last saw.
            SharedPointNames.Current = names.Select(item => item.Id == CastleCandles ? item with { Name = "Castle/AllCandles" } : item).ToArray();
            Require(PointSetTable.Extract(graph).Sets.Single().Shared!.Name == "Castle/AllCandles", "A renamed shared name is still read by its id.");
            SharedPointNames.Current = names;
            Require(PointSetTable.Extract(Shared(curveGraph, splineId, Guid.NewGuid(), "SM_Chandelier_A/Candles")).Sets.Single().Shared!.Id == CandlesA,
                "An unknown id falls back to the name.");
            Expect(() => PointSetTable.Extract(Shared(curveGraph, splineId, Guid.NewGuid(), "Nowhere/Points")), "is not registered in this project");
            Expect(() => PointSetTable.Extract(Shared(curveGraph, splineId, Guid.Empty, "")), "choose the shared name");

            // Dependencies: a soft read of the points channel keyed by the name, carrying the registry id; registered
            // names never dangle, an unregistered one is a warning; the package table keeps the id.
            var list = EffectDependencies.Collect(graph, null, "Candles");
            var read = list.Edges.Single(edge => edge.To == DependencyKeys.Channel(DependencyChannelCategory.Points, "Castle/Candles"));
            Require(read is { Kind: DependencyEdgeKind.Read, Strength: DependencyStrength.Soft } &&
                    list.Targets.Single(target => target.Key == read.To).Id == CastleCandles, "External Points is a soft points read with the registry id.");
            var project = ProjectDependencyIndex.Build([new DependencyDocument(graph, null, "Candles"),
                new DependencyDocument(Shared(curveGraph, splineId, Guid.NewGuid(), "Lost/Points"), null, "Lost")]);
            var issues = DependencyChecks.Run(project);
            Require(issues.Count == 1 && issues[0] is { Kind: DependencyIssueKind.UnregisteredName, Tag: "Lost/Points" },
                "Only the unregistered shared name is a problem: " + string.Join("; ", issues.Select(DependencyText.Describe)));
            var dependency = PackageDependency.From(graph).Single(item => item.Kind == PackageDependencyKind.Read);
            Require(dependency is { Category: DependencyChannelCategory.Points, Name: "Castle/Candles" } && dependency.Id == CastleCandles,
                "The package lists the points read with its registry id.");

            Play(graph, system, library);
            // #377: the same in an Effect node.
            Play(Placed(graph, null, out var node, out var inner), inner, library, node);
            FixedNames(graph, names);
        }
        finally { SharedPointNames.Current = saved; }
    }

    private static void Registry(IReadOnlyList<SharedPointName> names)
    {
        Require(SharedPointNames.Parse(SharedPointNames.Serialize(names)).Select(item => item.Name).SequenceEqual(names.Select(item => item.Name)),
            "The registry round-trips through JSON.");
        Expect(() => SharedPointNames.Validate([new(Guid.NewGuid(), "/Bad", [])]), "use the owning asset's name");
        Expect(() => SharedPointNames.Validate([new(Guid.NewGuid(), "A//B", [])]), "use the owning asset's name");
        Expect(() => SharedPointNames.Validate([new(CandlesA, "A/B", []), new(CandlesA, "A/C", [])]), "its id is used twice");
        Expect(() => SharedPointNames.Validate([new(Guid.NewGuid(), "A/B", [new(SharedPointNames.AliveAttribute)])]), "is given to every read");
        Expect(() => SharedPointNames.Validate([new(Guid.NewGuid(), "A/B", [new("Size", "Float5")])]), "is not Float");
        Expect(() => SharedPointNames.Validate([.. names.Take(2), new(CastleCandles, "Castle/Candles", [], [CandlesA])]), "Give them the same attributes");
        Expect(() => SharedPointNames.Validate([.. names.Take(2), new(CastleCandles, "Castle/Candles", [new("Flame")], [Guid.NewGuid()])]), "not registered");
        Expect(() => SharedPointNames.Validate([.. names, new(Guid.NewGuid(), "Castle/More", [new("Flame")], [CastleCandles])]), "list its names instead");
        Require(SharedPointNames.IsValidName("SM_Chandelier_A/Candles") && !SharedPointNames.IsValidName("A/") && !SharedPointNames.IsValidName("A\u0001"),
            "Names follow the Core rule.");
    }

    // #367: the names LIBERA FX converts: their types, what the package carries, and that any other name is as before.
    private static void FixedNames(GraphSnapshot graph, IReadOnlyList<SharedPointName> names)
    {
        static SharedPointName Named(string attributes) => new(Guid.NewGuid(), "A/B", SharedPointNames.ParseAttributes(attributes));
        const string text = "Normal:Float3, Velocity:Float3, Rotation:Float4, Radius:Float, Aim:Float3";
        Require(SharedPointNames.AttributeText(SharedPointNames.ParseAttributes("Normal, Velocity, Rotation, Radius, Aim:Vector3")) == text, "A fixed name brings its type.");
        Require(SharedPointNames.AttributeText(SharedPointNames.Parse(SharedPointNames.Serialize([Named(text)])).Single().Attributes) == text, "The registry keeps them, Normal too.");
        Expect(() => Named("Velocity:Float4"), "'Velocity' is Float4, but LIBERA FX converts this name from the game's axes and units as Float3. For other content choose another name");
        Expect(() => SharedPointNames.Validate([Named("Normal, Normal")]), "'Normal' is declared twice");
        Expect(() => SharedPointNames.Validate([Named("Position:Float3")]), "'Position' is a built-in attribute");

        SharedPointRead Read(params SharedPointAttribute[] attributes)
        {
            SharedPointNames.Current = names.Select(item => item with { Attributes = attributes }).ToArray();
            return PointSetTable.Extract(graph).Sets.Single().Shared!;
        }
        Require(Read(new("Tint", "Float3"), new("Normal", "Float3"), new("Radius"), new("Rotation", "Float4"), new("Velocity", "Float3")).Columns.SequenceEqual(
            [("Tint", 0, 0), ("Normal", 0, 1), ("Radius", 1, 4), ("Rotation", 2, 3), ("Velocity", 3, 2), (SharedPointNames.AliveAttribute, 4, 0)]),
            "Each fixed name has its number, and Normal no column.");
        Require(PointSetTable.Extract(graph).Columns.All(column => column.Name != "Normal"), "Normal is the point's own.");
        // A project from before with other content under a fixed name still opens; the compile names the attribute.
        Expect(() => Read(new SharedPointAttribute("Velocity")), "shared name 'Castle/Candles': attribute 'Velocity' is Float, but");

        // The package: Radius is 4 in the high four bits of its column byte, a plain name of the same length 0.
        byte[] Package(string attribute)
        {
            Read(new SharedPointAttribute(attribute));
            return SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        }
        static bool Carries(byte[] package, string attribute, byte value) => Enumerable.Range(0, package.Length - 6).Any(index =>
            package[index + 6] == value && System.Text.Encoding.UTF8.GetString(package, index, 6) == attribute);
        Require(Carries(Package("Radius"), "Radius", 4 << 4) && !Carries(Package("Weight"), "Weight", 4 << 4) && Carries(Package("Weight"), "Weight", 0), "The number is beside the column.");
        SharedPointNames.Current = names;
    }

    // The Attribute Graph's source replaced by External Points reading a shared name.
    private static GraphSnapshot Shared(GraphSnapshot curveGraph, Guid splineId, Guid id, string name) =>
        Spawn(Source(curveGraph, splineId, PointSetTable.ExternalPointsKind, ("source", "string", "shared"),
            ("shared", "string", id == Guid.Empty ? "" : id.ToString("D")), ("sharedName", "string", name)), stage => Pick(stage, "vertex", 1));

    // Two chandeliers publish (Unreal units: centimetres, Z up); one effect in the shared world spawns on all their
    // candles: three at height 2 m from A, two at 3 m from B.
    private static void Play(GraphSnapshot graph, Guid system, nint library, Guid effectNode = default)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<Create>("libera_spawnable_host_create");
        var release = Export<Release>("libera_spawnable_host_release");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        if (effectNode != Guid.Empty) (count, particle) = Inside(effectNode, library);
        var worldCreate = Export<WorldCreate>("libera_effect_world_create");
        var worldAdvance = Export<WorldAdvance>("libera_effect_world_advance");
        var worldRelease = Export<WorldRelease>("libera_effect_world_release");
        var publish = Export<SetSharedPoints>("libera_effect_world_set_shared_points");
        var stats = Export<SharedStats>("libera_effect_world_shared_point_stats");
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
        Check(worldCreate(4, 0, out var world));
        Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            var unreal = new SharedBasis { AxisX = 2, AxisY = 3, AxisZ = 1, UnitsPerMetre = 100 };
            string[] attributes = ["Flame"];
            Check(publish(world, 1, "SM_Chandelier_A/Candles", [0, 0, 200, 100, 0, 200, 200, 0, 200], [1, 2, 3], 3, attributes, 1,
                [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0], ref unreal));
            Check(publish(world, 2, "SM_Chandelier_B/Candles", [0, 500, 300, 0, 600, 300], [1, 2], 2, attributes, 1,
                [1, 0, 0, 0, 1, 0, 0, 0], ref unreal));
            var frames = new SharedFrame[] { new() { Host = host, Time = 0, Delta = 0 } };
            Check(worldAdvance(world, frames, 1, frames.Max(entry => entry.Delta)));
            Check(frames[0].Result);
            var positions = Positions(host, system, count, particle, memory);
            Require(positions.Length > 0 && positions.All(p => Math.Abs(p.Y - 2) < 1e-4 || Math.Abs(p.Y - 3) < 1e-4) &&
                    positions.Any(p => Math.Abs(p.Y - 3) < 1e-4) && positions.Any(p => Math.Abs(p.Y - 2) < 1e-4),
                "The particles start on the candles of both chandeliers.");
            var counts = new SharedStatsData { StructSize = (uint)Marshal.SizeOf<SharedStatsData>() };
            Check(stats(world, "SM_Chandelier_B/Candles", ref counts));
            Require(counts is { Publishers: 1, Points: 2, Readers: 1 }, "The registry counts B's publisher, points and reader.");
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            Check(release(host));
            Check(worldRelease(world));
        }
    }

    [StructLayout(LayoutKind.Sequential)] private struct SharedBasis { public int AxisX, AxisY, AxisZ; public double UnitsPerMetre; }
    [StructLayout(LayoutKind.Sequential)] private struct SharedFrame { public ulong Host; public double Time, Delta; public int Result; public uint Reserved; }
    [StructLayout(LayoutKind.Sequential)]
    private struct SharedStatsData
    {
        public uint StructSize, ExplicitSchema;
        public ulong Publishers, Points, RejectedPublishers, DroppedPoints, MissingAttributes, Readers;
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldCreate(uint effects, ulong workerThreads, out ulong world); // #251: 0 = one thread
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldAdvance(ulong world, [In, Out] SharedFrame[] frames, uint count, double worldDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int WorldRelease(ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetSharedPoints(ulong world, ulong publisher,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] positions, ulong[] ids, uint count,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] attributes, uint attributeCount, float[] values,
        ref SharedBasis basis);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SharedStats(ulong world, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, ref SharedStatsData stats);
}
