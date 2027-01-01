using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// Writing to Fields (world-layers.md §4.6) and the engine glue (§8: W7a external
// shapes, W7b queries, physics events). A Gust (an effect that only publishes a
// box of wind for a quarter second, with physics) blows Leaf particles; a Pebble
// effect reads a Hand sphere the engine registers.
internal static partial class WorldFieldTests
{
    private static readonly LiberaCoordinateBasis UnityBasis = new() { AxisX = 1, AxisY = 2, AxisZ = 3, UnitsPerMetre = 1 };
    private static readonly LiberaCoordinateBasis UnrealBasis = new() { AxisX = 2, AxisY = 3, AxisZ = 1, UnitsPerMetre = 100 };

    // The Field nodes' settings are labelled choices, and settings that do nothing are disabled.
    private static void VerifySettingsUi()
    {
        var publish = Definition("WorldFieldPublishAttractor");
        string Enum(GraphNodeDefinition node, string id) =>
            GraphEnumDefinition.TryGetTypeId(node.Parameters.Single(item => item.Id == id).Type, out var typeId) &&
            GraphEnumDefinition.All.TryGetValue(typeId, out var enumeration) ? enumeration.Name : "";
        Require(Enum(publish, "coreShape") == "WorldFieldShape" && Enum(publish, "forceMode") == "WorldFieldPush" &&
                Enum(publish, "timeShape") == "WorldFieldTime" && Enum(Definition("WorldFieldCollectFields"), "combine") == "WorldFieldCombine" &&
                Enum(Definition("WorldFieldCollectExternal"), "queryMode") == "WorldFieldMatch" &&
                Enum(Definition("WorldFieldCollectParticles"), "shape") == "WorldFieldParticleShape",
            "Field settings are choices.");
        NodeParameterCondition When(string id) => publish.Parameters.Single(item => item.Id == id).EnabledWhen!;
        var number = (int value) => JsonSerializer.SerializeToElement(value);
        Require(When("extent").IsMet(number(1)) && When("extent").IsMet(number(2)) && !When("extent").IsMet(number(0)) &&
                When("direction").IsMet(number(1)) && When("direction").IsMet(number(2)) && !When("direction").IsMet(number(0)) &&
                When("duration").IsMet(number(2)) && !When("duration").IsMet(number(0)) &&
                publish.Parameters.All(item => item.DisplayNameKey is not null),
            "Half size, Direction and Duration are enabled only when they matter.");
    }

    public static void Writes()
    {
        Require(Definition("WorldFieldCollectExternal").Layers.SequenceEqual(["field"]), "Collect External Shapes lives in the Field Graph.");
        VerifySettingsUi();
        var gust = Gust();
        var table = WorldFieldTable.Extract(gust);
        var wind = table.Fields.Single();
        Require(wind.PublishShape == WorldFieldPublishShape.Box && wind.Extent == (1, 1, 1) && wind.ForceMode == WorldFieldForceMode.Direction &&
            wind.Direction == (0, 1, 0) && wind.TimeShape == WorldFieldTimeShape.Burst && wind.Duration == .25 && wind.Physics && table.NeedsWorld,
            "Publish Field reads its shape, push, time and physics.");
        var shapes = WorldFieldTable.Extract(Pebble()).Fields.Single();
        Require(shapes.Kind == WorldFieldKind.CollectExternal && !shapes.ExcludeSelf && shapes.MaxSources == 64 && shapes.Combine == WorldFieldCombine.Add,
            "Collect External Shapes collects by tag from the engine.");
        Expect(() => WorldFieldTable.Extract(WithPublish(("coreShape", 3))), "Shape must be 0 (sphere), 1 (box) or 2 (capsule)");
        // Primitive Field (docs/design/field-kinds.md): capsule, shell, growth and delay.
        var primitive = WorldFieldTable.Extract(WithPublish(("coreShape", 2), ("extent", new[] { .5, 3, .5 }), ("shell", 1d), ("growth", -2d), ("delay", .5))).Fields.Single();
        Require(primitive.PublishShape == WorldFieldPublishShape.Capsule && primitive.Extent == (.5, 3, .5) && primitive.Shell == 1 &&
            primitive.Growth == -2 && primitive.Delay == .5, "Primitive Field reads its capsule, shell, growth and delay.");
        Expect(() => WorldFieldTable.Extract(WithPublish(("shell", -1d))), "Shell must be 0 to 1000000 metres");
        Expect(() => WorldFieldTable.Extract(WithPublish(("delay", -1d))), "Delay must be 0 to 1000000 seconds");
        Expect(() => WorldFieldTable.Extract(WithPublish(("growth", 2e6))), "Growth must be");
        Expect(() => WorldFieldTable.Extract(WithPublish(("forceMode", 1), ("direction", new[] { 0d, 0, 0 }))), "Direction must not be zero");
        Expect(() => WorldFieldTable.Extract(WithPublish(("timeShape", 2), ("duration", 0d))), "Duration must be more than 0");
        Require(WorldFieldTable.Extract(WithPublish(("linger", 1.5))).Fields.Single().Linger == 1.5, "Publish Field reads Linger.");
        Expect(() => WorldFieldTable.Extract(WithPublish(("linger", -1d))), "Linger must be 0 to 1000000 seconds");
        Expect(() => WorldFieldTable.Extract(WithField(new GraphSnapshot([], []), Field("WorldFieldCollectFields", "W", ["Libera.Wind"], ("combine", 3d)))),
            "Combine must be 0 (add), 1 (strongest) or 2 (weakest)");
        Expect(() => WorldFieldTable.Extract(WithField(new GraphSnapshot([], []), Field("WorldFieldCollectExternal", "S", []))), "choose at least one tag");

        var gustPackage = SpawnableGroupPackage.Compile(gust);
        Require(gustPackage.CpuPrograms.Length > 8 && BitConverter.ToUInt32(gustPackage.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage &&
            BitConverter.ToInt32(gustPackage.CpuPrograms.AsSpan(4, 4)) == 0, "An effect that only publishes still carries its Field in a CPU world.");
        var leaf = Leaf();
        var pebble = Placed(Pebble(), "Pebble", 4);
        GraphValidator.ValidateDocument(leaf);
        GraphValidator.ValidateDocument(pebble);

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var createWorld = Export<CreateWorld>("libera_effect_world_create");
            var advanceWorld = Export<AdvanceWorld>("libera_effect_world_advance");
            var releaseWorld = Export<ReleaseWorld>("libera_effect_world_release");
            var setShape = Export<SetExternalShape>("libera_effect_world_set_external_shape");
            var removeShape = Export<RemoveExternalShape>("libera_effect_world_remove_external_shape");
            var query = Export<QueryFields>("libera_effect_world_query_fields");
            var physics = Export<PhysicsEvents>("libera_effect_world_physics_events");
            ulong Host(GraphSnapshot graph)
            {
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                return host;
            }
            var gustHost = Host(gust);
            var leafHost = Host(leaf);
            var pebbleHost = Host(pebble);
            Check(createWorld(8, 0, out var world));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                // The Pebble's Draw Matrix sits at x = 4: its particles (1,0,0) and (2,0,0) are at world x = 5 and 6.
                // The Hand: a sphere of radius 0.5 m at world (5, 0, 0) moving at 4 m/s along +z, given in
                // Unreal coordinates (centimetres; effect X = Unreal Y, Y = Z, Z = X).
                var hand = new LiberaExternalFieldShape
                {
                    Center = [0, 500, 0], Axes = [1, 0, 0, 0, 1, 0, 0, 0, 1], Extent = [50, 0, 0], Velocity = [400, 0, 0],
                    Strength = 1, Channels = [0, 0, 0, 0]
                };
                Check(setShape(world, 7, ["Libera.Hand.Left"], 1, ref hand, ref UnrealBasisRef(), null, 0));
                var rock = hand with { Center = [0, 0, 0] };
                Check(setShape(world, 8, ["Libera.Rock"], 1, ref rock, ref UnrealBasisRef(), null, 0));
                Require(setShape(world, 9, ["Libera.Hand"], 1, ref Bad(hand), ref UnrealBasisRef(), null, 0) != 0, "A shape with a zero axis is rejected.");
                var frames = new EffectFrame[3];
                var events = new LiberaFieldPhysicsEvent[4];
                uint Step(double time, double delta)
                {
                    frames[0] = new EffectFrame { Host = gustHost, Time = time, Delta = delta };
                    frames[1] = new EffectFrame { Host = leafHost, Time = time, Delta = delta };
                    frames[2] = new EffectFrame { Host = pebbleHost, Time = time, Delta = delta };
                    Check(advanceWorld(world, frames, 3, frames.Max(entry => entry.Delta)));
                    foreach (var frame in frames) Check(frame.Result);
                    Check(physics(world, ref UnrealBasisRef(), events, (uint)events.Length, out var sent));
                    return sent;
                }
                double[] Color(ulong host, GraphSnapshot graph, string system, long id)
                {
                    var key = graph.Nodes.Single(node => node.Name == system).Id.ToByteArray(true);
                    Check(count(host, key, out var alive));
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, key, index, memory));
                        if (Marshal.ReadInt64(memory) != id) continue;
                        return Enumerable.Range(0, 4).Select(lane => CpuParticleSnapshotLayout.Lane(memory, 3 + lane)).ToArray();
                    }
                    throw new InvalidOperationException($"{system} particle {id} is not alive ({alive} alive).");
                }

                // The Burst sends its one impulse on the first frame, in Unreal units and axes.
                Require(Step(0, 0) == 1 && events[0].Impulse == 1 && events[0].ForceMode == 1 && Near(events[0].Strength, 300) &&
                    Near(events[0].Direction[2], 1) && Near(events[0].Radius, 200 + 100 * Math.Sqrt(3)),
                    $"The burst sends one impulse: {events[0].Strength} along ({string.Join(", ", events[0].Direction)}).");
                Require(Step(.1, .1) == 0, "A burst sends its impulse once.");
                // Leaf particles: x = 1 is on the box (full push +y), x = 2 is 1 outside it (half push).
                var inside = Color(leafHost, leaf, "Leaf", 1);
                var outside = Color(leafHost, leaf, "Leaf", 2);
                Require(Near(inside[1], 3) && Near(inside[0], 0) && inside[3] == 1, $"Wind blows +y inside the box: {string.Join(", ", inside)}");
                Require(Near(outside[1], 1.5) && Near(outside[3], .5), $"Wind fades outside the box: {string.Join(", ", outside)}");
                // The game queries the wind (W7b) where the outside Leaf is: Unreal (0, 200, 0); the push is up (Unreal +z).
                var result = new LiberaFieldQueryResult();
                Check(query(world, ["Libera.Wind"], 1, 0, 0, [0, 200, 0], ref UnrealBasisRef(), ref result));
                Require(Near(result.Force[2], 150) && Near(result.Force[0], 0) && Near(result.Influence, .5) && result.Count == 1,
                    $"A query reads the published wind in Unreal units: ({string.Join(", ", result.Force)}).");
                Check(query(world, ["Libera.Fire"], 1, 0, 0, [0, 200, 0], ref UnrealBasisRef(), ref result));
                Require(result.Count == 0 && result.Force.All(value => value == 0), "A query by another tag reads nothing.");
                // Pebble reads the Hand: x = 5 at its center (inside, -0.5), x = 6 half a metre outside (push 2 * 0.5).
                var center = Color(pebbleHost, pebble, "Pebble", 1);
                var near = Color(pebbleHost, pebble, "Pebble", 2);
                Require(Near(center[1], -.5) && center[2] == 1 && Near(center[0], 4), $"Inside the Hand: {string.Join(", ", center)}");
                Require(Near(near[1], .5) && near[2] == 0 && Near(near[3], 1) && Near(near[0], 4), $"Next to the Hand: {string.Join(", ", near)}");

                // After the burst the wind is gone (Fields are read as they were at the start of the
                // frame, so one frame later); a removed shape is gone from the next frame.
                Check(removeShape(world, 7));
                Step(.3, .2);
                Require(Color(pebbleHost, pebble, "Pebble", 2)[2] == 0 && Color(pebbleHost, pebble, "Pebble", 2)[3] == 0,
                    "A removed shape no longer pushes.");
                Step(.5, .2);
                Require(Color(leafHost, leaf, "Leaf", 2)[3] == 0, "The burst is over after its Duration.");
                Check(query(world, ["Libera.Wind"], 1, 0, 0, [0, 200, 0], ref UnrealBasisRef(), ref result));
                Require(result.Count == 0, "Nothing to query once the burst is over.");
            }
            finally
            {
                Marshal.FreeHGlobal(memory);
                Check(releaseWorld(world));
                Check(release(gustHost));
                Check(release(leafHost));
                Check(release(pebbleHost));
            }
        }
        finally
        {
            try { PreviewCopiesShareFields(library); }
            finally { NativeLibrary.Free(library); }
        }
    }

    private static LiberaCoordinateBasis unrealBasisStorage = UnrealBasis;
    private static ref LiberaCoordinateBasis UnrealBasisRef() { unrealBasisStorage = UnrealBasis; return ref unrealBasisStorage; }
    private static LiberaExternalFieldShape badStorage;
    private static ref LiberaExternalFieldShape Bad(LiberaExternalFieldShape shape)
    {
        badStorage = shape with { Axes = [0, 0, 0, 0, 1, 0, 0, 0, 1] };
        return ref badStorage;
    }

    // Gust: publishes only a box of wind (half size 1, reach 2) blowing +y at 3 for 0.25 s, with physics.
    private static GraphSnapshot Gust(params (string Id, object Value)[] overrides)
    {
        var parameters = new List<NodeParameterSnapshot>
        {
            Parameter("fieldName", "string", "Gust"), Parameter("radius", "float", 2d), Parameter("strength", "float", 3d),
            Parameter("coreShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e12", 1), Parameter("extent", "vector3", new[] { 1d, 1, 1 }), Parameter("forceMode", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e13", 1),
            Parameter("direction", "vector3", new[] { 0d, 1, 0 }), Parameter("timeShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e14", 1), Parameter("duration", "float", .25),
            Parameter("physics", "bool", true)
        };
        foreach (var (id, value) in overrides)
        {
            parameters.RemoveAll(parameter => parameter.Id == id);
            parameters.Add(new NodeParameterSnapshot(id, value is double[] ? "vector3" : "float", JsonSerializer.SerializeToElement(value)));
        }
        var node = Node("WorldFieldPublishAttractor") with { Parameters = GraphLayers.WithTags(parameters, ["Libera.Wind"]) };
        return WithField(new GraphSnapshot([], []), node);
    }

    private static GraphSnapshot WithPublish(params (string Id, object Value)[] overrides) => Gust(overrides);

    // #179 preview copies: one package that publishes an always-on box of wind (half size 10 m, +y at 3) tagged
    // Libera.Wind and whose Leaf particles read every Libera.Wind Field, its own included (Exclude this effect off).
    // Copies that share one World Field frame read 3 per copy; a copy stepped on its own reads only its own 3.
    // With Linger the box is small: a Field that reaches over more than 32768 of the wind grid's 1 m cells never lingers.
    internal static GraphSnapshot PreviewWind(double linger = 0)
    {
        var gust = Node("WorldFieldPublishAttractor") with
        {
            Parameters = GraphLayers.WithTags(
            [
                Parameter("fieldName", "string", "Gust"), Parameter("radius", "float", linger > 0 ? 4d : 12d), Parameter("strength", "float", 3d),
                Parameter("coreShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e12", 1), Parameter("extent", "vector3", linger > 0 ? new[] { 3d, 3, 3 } : new[] { 10d, 10, 10 }),
                Parameter("forceMode", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e13", 1), Parameter("direction", "vector3", new[] { 0d, 1, 0 }),
                Parameter("timeShape", "enum:a17e0000-82d7-4b6a-9f15-6e2d0a7b5e14", 0),
                .. linger > 0 ? new[] { Parameter("linger", "float", linger) } : []
            ], ["Libera.Wind"])
        };
        var wind = Node("WorldFieldCollectFields") with
        {
            Parameters = GraphLayers.WithTags([Parameter("fieldName", "string", "Wind"), Parameter("excludeSelf", "bool", false)], ["Libera.Wind"])
        };
        var fields = WithField(WithField(new GraphSnapshot([], []), gust), wind);
        return OwnerPlaced(Reader("Leaf", fields, "Wind", ("force", "x"), ("force", "y"), ("force", "z"), ("influence", null)));
    }

    // Two hosts of the preview wind package in one effect world read both winds (6); one host on its own reads 3.
    private static void PreviewCopiesShareFields(nint library)
    {
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var create = Export<CreateHost>("libera_spawnable_host_create");
        var release = Export<Release>("libera_spawnable_host_release");
        var advance = Export<Advance>("libera_spawnable_host_advance");
        var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
        var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
        var createWorld = Export<CreateWorld>("libera_effect_world_create");
        var advanceWorld = Export<AdvanceWorld>("libera_effect_world_advance");
        var releaseWorld = Export<ReleaseWorld>("libera_effect_world_release");
        var graph = PreviewWind();
        GraphValidator.ValidateDocument(graph);
        var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph)));
        var key = graph.Nodes.Single(node => node.Name == "Leaf").Id.ToByteArray(true);
        var hosts = new ulong[3];
        for (var index = 0; index < hosts.Length; ++index)
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out hosts[index]));
        Check(createWorld(8, 0, out var world));
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            double WindY(ulong host)
            {
                Check(count(host, key, out var alive));
                Require(alive == 2, $"Both Leaf particles are alive ({alive}).");
                Check(particle(host, key, 0, memory));
                return CpuParticleSnapshotLayout.Lane(memory, 4);
            }
            var frames = new EffectFrame[2];
            for (var step = 0; step <= 4; ++step)
            {
                var time = step / 60.0;
                var delta = step == 0 ? 0 : 1 / 60.0;
                Check(advance(hosts[2], time, delta));
                frames[0] = new EffectFrame { Host = hosts[0], Time = time, Delta = delta };
                frames[1] = new EffectFrame { Host = hosts[1], Time = time, Delta = delta };
                Check(advanceWorld(world, frames, 2, frames.Max(entry => entry.Delta)));
                foreach (var frame in frames) Check(frame.Result);
            }
            Require(Near(WindY(hosts[2]), 3), $"A copy stepped alone reads only its own wind: {WindY(hosts[2])}.");
            Require(Near(WindY(hosts[0]), 6) && Near(WindY(hosts[1]), 6),
                $"Two copies in one world read both winds: {WindY(hosts[0])}, {WindY(hosts[1])}.");
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            Check(releaseWorld(world));
            foreach (var host in hosts) Check(release(host));
        }
    }


    // Leaf: two particles at x = 1 and 2 that record the wind (force xyz, influence).
    private static GraphSnapshot Leaf() =>
        Reader("Leaf", WithField(new GraphSnapshot([], []), Field("WorldFieldCollectFields", "Wind", ["Libera.Wind"])), "Wind",
            ("force", "x"), ("force", "y"), ("force", "z"), ("influence", null));

    // Pebble: two particles that record the Hand (velocity z, distance, inside, force x).
    private static GraphSnapshot Pebble() =>
        Reader("Pebble", WithField(new GraphSnapshot([], []), Field("WorldFieldCollectExternal", "Shapes", ["Libera.Hand"], ("radius", 1d), ("strength", 2d))),
            "Shapes", ("velocity", "z"), ("distance", null), ("inside", null), ("force", "x"));

    private static GraphSnapshot Reader(string name, GraphSnapshot fields, string field, params (string Port, string? Axis)[] lanes)
    {
        var system = System(name, (spawn, output, nodes, edges) =>
        {
            var id = Node("CpuParticleId");
            var compose = Node("ScalarToVector3");
            var mask = Node("MultiplyVector3", Parameter("b", "vector3", new[] { 1d, 0, 0 }));
            nodes.AddRange([id, compose, mask]);
            edges.AddRange([new(id.Id, compose.Id, "a", "value"), new(compose.Id, mask.Id, "a"), new(mask.Id, output.Id, "position")]);
        }, (update, output, nodes, edges) =>
        {
            var read = Node("CpuParticleWorldField", Parameter("field", "string", field));
            var rgba = Node("ComposeVector4");
            var color = Node("Vector4ToColor");
            nodes.AddRange([read, rgba, color]);
            var breaks = new Dictionary<string, GraphNodeSnapshot>();
            string[] channels = ["r", "g", "b", "a"];
            for (var lane = 0; lane < 4; ++lane)
            {
                var (port, axis) = lanes[lane];
                if (axis is null)
                {
                    edges.Add(new(read.Id, rgba.Id, channels[lane], port));
                    continue;
                }
                if (!breaks.TryGetValue(port, out var split))
                {
                    split = Node(port == "channels" ? "BreakVector4" : "BreakVector3"); // #100: Channels are a Vector4
                    breaks[port] = split;
                    nodes.Add(split);
                    edges.Add(new(read.Id, split.Id, "a", port));
                }
                edges.Add(new(split.Id, rgba.Id, channels[lane], axis));
            }
            edges.AddRange([new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        }, burst: 2);
        return fields with { Nodes = [.. fields.Nodes, system] };
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct LiberaCoordinateBasis
    {
        public int AxisX, AxisY, AxisZ;
        public double UnitsPerMetre;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private record struct LiberaExternalFieldShape
    {
        public uint Type, Reserved;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Center;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 9)] public double[] Axes;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Extent;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Velocity;
        // #100: multiplies the reader's push strength; four values readers get from the nearest shape.
        public double Strength;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4)] public double[] Channels;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct LiberaFieldQueryResult
    {
        public double Influence, Inside, Distance, Count;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Direction;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Nearest;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Force;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct LiberaFieldPhysicsEvent
    {
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Position;
        [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Direction;
        public double Radius, Strength;
        public uint ForceMode, Impulse;
        public double Speed;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SetExternalShape(ulong world, ulong id, [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] tags,
        uint tagCount, ref LiberaExternalFieldShape shape, ref LiberaCoordinateBasis basis, ulong[]? ignoredHosts, uint ignoredHostCount);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int RemoveExternalShape(ulong world, ulong id);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int QueryFields(ulong world, [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] tags,
        uint tagCount, uint mode, uint combine, double[] position, ref LiberaCoordinateBasis basis, ref LiberaFieldQueryResult result);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int PhysicsEvents(ulong world, ref LiberaCoordinateBasis basis, [In, Out] LiberaFieldPhysicsEvent[] events, uint capacity, out uint count);
}
