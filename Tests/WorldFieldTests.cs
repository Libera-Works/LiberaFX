using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// World Field (#82 W2): Fields span every effect in one EffectWorld. The
// "Genki-dama" pair: a Crystal publishes an attractor and collects nearby
// Ki-tagged particles; an Aura (tagged Ki) collects attractors and reads the pull.
internal static class WorldFieldTests
{
    public static void Run()
    {
        Require(Definition("CpuParticleWorldFieldScalar").IsInternalRuntime && Definition("CpuParticleWorldFieldVec3").IsInternalRuntime &&
            !Definition("CpuParticleWorldField").IsInternalRuntime, "World Field is an author node lowered to hidden runtime reads.");
        Require(Definition("WorldFieldCollectParticles").Layers.SequenceEqual(["field"]) &&
            !GraphLayers.Allows(Definition("WorldFieldPublishAttractor"), GraphLayer.Effect) &&
            !GraphLayers.Allows(Definition("CpuParticleWorldField"), GraphLayer.Field), "Field nodes live only in the Field graph.");

        var crystal = Crystal();
        var aura = Aura();
        GraphValidator.ValidateDocument(crystal);
        GraphValidator.ValidateDocument(aura);
        var crystalPackage = SpawnableGroupPackage.Compile(crystal);
        var auraPackage = SpawnableGroupPackage.Compile(aura);
        Require(SpawnableGroupPackage.Compile(crystal).CpuPrograms.SequenceEqual(crystalPackage.CpuPrograms), "World Field lowering is deterministic.");
        Require(BitConverter.ToUInt32(crystalPackage.CpuPrograms.AsSpan(0, 4)) == 6 && BitConverter.ToUInt32(auraPackage.CpuPrograms.AsSpan(0, 4)) == 6,
            "Effects with Fields or tags carry CPU package v6.");

        // Zero cost when unused: no Field graph and no tags keep the old payload.
        var plain = GraphLayers.StripLayers(crystal);
        plain = plain with { Nodes = plain.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, []) }).ToArray() };
        plain = ReplaceFieldRead(plain, null);
        Require(BitConverter.ToUInt32(SpawnableGroupPackage.Compile(plain).CpuPrograms.AsSpan(0, 4)) < 5, "Effects without Fields keep the earlier CPU payload.");

        Expect(() => SpawnableGroupPackage.Compile(ReplaceFieldRead(crystal, "Missing")), "not in this effect's Field graph");
        Expect(() => SpawnableGroupPackage.Compile(ReplaceFieldRead(GraphLayers.StripLayers(crystal), "Ki")), "Field graph is empty");
        Expect(() => WorldFieldTable.Extract(WithField(crystal, Field("WorldFieldCollectParticles", "Untagged", []))), "choose at least one tag");
        Expect(() => WorldFieldTable.Extract(WithField(crystal, Field("WorldFieldCollectParticles", "Ki", ["Ki"]))), "unique");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libra_spawnable_host_create");
            var release = Export<Release>("libra_spawnable_host_release");
            var setWorld = Export<SetWorld>("libra_spawnable_host_set_world_matrix");
            var count = Export<Count>("libra_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libra_spawnable_host_cpu_particle_at");
            var createWorld = Export<CreateWorld>("libra_effect_world_create");
            var advanceWorld = Export<AdvanceWorld>("libra_effect_world_advance");
            var releaseWorld = Export<ReleaseWorld>("libra_effect_world_release");
            var crystalBytes = SpawnableGroupPackageBinary.Serialize(crystalPackage);
            var auraBytes = SpawnableGroupPackageBinary.Serialize(auraPackage);
            Check(create(crystalBytes, (ulong)crystalBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var crystalHost));
            Check(create(auraBytes, (ulong)auraBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var auraHost));
            Check(createWorld(8, 2, out var world));
            var memory = Marshal.AllocHGlobal(80);
            try
            {
                // The Aura sits 3 units along +X: its particles (1,0,0) and (2,0,0) are at world x = 4 and 5.
                double[] translated = [1, 0, 0, 3, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
                Check(setWorld(auraHost, translated));
                var frames = new EffectFrame[2];
                for (var step = 0; step < 3; ++step)
                {
                    var time = step * .1;
                    var delta = step == 0 ? 0 : .1;
                    frames[0] = new EffectFrame { Host = crystalHost, Time = time, Delta = delta };
                    frames[1] = new EffectFrame { Host = auraHost, Time = time, Delta = delta };
                    Check(advanceWorld(world, frames, 2));
                    Check(frames[0].Result);
                    Check(frames[1].Result);
                }
                double[] Color(ulong host, GraphSnapshot graph, string system, long id)
                {
                    var key = graph.Nodes.Single(node => node.Name == system).Id.ToByteArray(true);
                    Check(count(host, key, out var alive));
                    for (uint index = 0; index < alive; ++index)
                    {
                        Check(particle(host, key, index, memory));
                        if (Marshal.ReadInt64(memory) != id) continue;
                        return Enumerable.Range(0, 4).Select(lane => BitConverter.Int64BitsToDouble(Marshal.ReadInt64(memory, 32 + lane * 8))).ToArray();
                    }
                    throw new InvalidOperationException($"{system} particle {id} is not alive ({alive} alive).");
                }
                // Crystal (world origin) collects Ki particles within 4.5: only the one at x = 4.
                var ki = Color(crystalHost, crystal, "Crystal", 1);
                Require(Near(ki[0], 1 - 4 / 4.5) && ki[1] == 1 && Near(ki[2], 4) && ki[3] == 1,
                    $"The Crystal sees the nearest Aura particle 4 away: {string.Join(", ", ki)}");
                // Aura particles are pulled toward the Crystal: force = -x̂ · strength · (1 - d / 10).
                var near = Color(auraHost, aura, "Aura", 1);
                var far = Color(auraHost, aura, "Aura", 2);
                Require(Near(near[0], -.6 * 2) && Near(near[1], 0) && Near(near[3], .6), $"The near Aura particle is pulled with weight 0.6: {string.Join(", ", near)}");
                Require(Near(far[0], -.5 * 2) && Near(far[3], .5), $"The far Aura particle is pulled with weight 0.5: {string.Join(", ", far)}");

                // Advanced on its own (outside an EffectWorld) a host sees an empty world.
                Check(Export<Advance>("libra_spawnable_host_advance")(auraHost, .3, .1));
                var alone = Color(auraHost, aura, "Aura", 1);
                Require(alone[0] == 0 && alone[3] == 0, $"Outside an EffectWorld nothing is collected: {string.Join(", ", alone)}");
            }
            finally
            {
                Marshal.FreeHGlobal(memory);
                Check(releaseWorld(world));
                Check(release(crystalHost));
                Check(release(auraHost));
            }
        }
        finally { NativeLibrary.Free(library); }
        VerifyCatalog(crystal);
        Akira();
        Console.WriteLine("World Field: Field table, lowering, v6 payload, zero-cost fallback, the cross-effect Genki-dama exchange and the AKIRA Field memory and topology passed.");
    }

    // W4: the AkiraField sample. Its Field "Swallowed" remembers the debris that came within 2.5 of
    // the center; the Topology graph draws Radial tethers from the center to what it holds.
    private static void Akira()
    {
        var graph = LiberaFx.Services.Samples.ParticleSamples.Create("AkiraField");
        GraphValidator.ValidateDocument(graph);
        var table = WorldFieldTable.Extract(graph);
        var index = table.Find(LiberaFx.Services.Samples.ParticleSamples.AkiraCapturedField);
        Require(index >= 0 && table.Fields[index].Memory && table.Fields[index].Forget == .3, "Swallowed remembers what comes in.");
        var package = SpawnableGroupPackage.Compile(graph);
        Require(BitConverter.ToUInt32(package.CpuPrograms.AsSpan(0, 4)) == 6, "Field memory travels in CPU package v6.");
        using (var scene = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var ribbon = scene.RootElement.GetProperty("nodes").EnumerateArray().Single(node => node.GetProperty("kind").GetString() == "ribbon")
                .GetProperty("ribbon");
            var topology = ribbon.GetProperty("topology");
            Require(ribbon.GetProperty("sourceKind").GetString() == "field" && ribbon.GetProperty("field").GetInt32() == index &&
                topology.GetProperty("rule").GetString() == "radial" && topology.GetProperty("maxParticles").GetInt32() == 512 &&
                topology.GetProperty("center").EnumerateArray().All(value => value.GetDouble() == 0) &&
                topology.GetProperty("tailWidth").GetDouble() == .3,
                "Ribbon Draw ◆Tethers draws the Field's captured particles with the Radial rule: " + ribbon);
        }
        // A Field that does not remember, or no rule, cannot be a Source.
        GraphSnapshot Edit(Func<GraphNodeSnapshot, GraphNodeSnapshot> field, bool dropRule = false)
        {
            GraphSnapshot Visit(GraphSnapshot current) => current with
            {
                Nodes = current.Nodes.Where(node => !(dropRule && node.Kind == TopologyLayer.RadialKind)).Select(node =>
                    node.Kind.Value == "WorldFieldCollectParticles" ? field(node)
                    : node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node).ToArray(),
                Connections = dropRule ? Rewire(current) : current.Connections
            };
            IReadOnlyList<GraphConnectionSnapshot> Rewire(GraphSnapshot current)
            {
                var radial = current.Nodes.FirstOrDefault(node => node.Kind == TopologyLayer.RadialKind);
                if (radial is null) return current.Connections;
                var source = current.Connections.Single(edge => edge.TargetNodeId == radial.Id).SourceNodeId;
                return current.Connections.Where(edge => edge.TargetNodeId != radial.Id)
                    .Select(edge => edge.SourceNodeId == radial.Id ? edge with { SourceNodeId = source } : edge).ToArray();
            }
            return Visit(graph);
        }
        Expect(() => SpawnableGroupPackage.Compile(Edit(node => node with { Parameters = [.. node.Parameters!.Where(p => p.Id != "memory")] })),
            "does not remember");
        Expect(() => SpawnableGroupPackage.Compile(Edit(node => node, dropRule: true)), "put a Trail, Chain or Radial");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libra_spawnable_host_create");
            var release = Export<Release>("libra_spawnable_host_release");
            var advance = Export<Advance>("libra_spawnable_host_advance");
            var read = Export<FieldRead>("libra_spawnable_host_cpu_field_read");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var snapshots = Marshal.AllocHGlobal(80 * 512);
            try
            {
                (ulong Id, double X, double Y, double Z)[] Captured()
                {
                    Check(read(host, (uint)index, 0, snapshots, 512, out var written));
                    return Enumerable.Range(0, (int)written).Select(i => ((ulong)Marshal.ReadInt64(snapshots, i * 80),
                        BitConverter.Int64BitsToDouble(Marshal.ReadInt64(snapshots, i * 80 + 8)),
                        BitConverter.Int64BitsToDouble(Marshal.ReadInt64(snapshots, i * 80 + 16)),
                        BitConverter.Int64BitsToDouble(Marshal.ReadInt64(snapshots, i * 80 + 24)))).ToArray();
                }
                Check(advance(host, 0, 0));
                Require(Captured().Length == 0, "Nothing is captured at the start: the debris spawns 5 away.");
                var peak = 0;
                for (var step = 1; step <= 150; ++step)
                {
                    Check(advance(host, step / 60.0, 1 / 60.0));
                    var captured = Captured();
                    peak = Math.Max(peak, captured.Length);
                    for (var i = 0; i < captured.Length; ++i)
                    {
                        var (id, x, y, z) = captured[i];
                        // Captured at the start of this step, then the debris moved at most one step.
                        Require(Math.Sqrt(x * x + y * y + z * z) <= 2.5 + 1e-9, $"Captured debris is within the Field: {x}, {y}, {z}");
                        Require(i == 0 || captured[i - 1].Id < id, "Captured debris comes in capture order.");
                    }
                }
                Require(peak > 4, $"The core swallows the debris over time (peak {peak}).");
                // Read past the end and the error cases.
                Check(read(host, (uint)index, 100000, snapshots, 4, out var none));
                Require(none == 0, "Reading past the end returns nothing.");
                Require(read(host, 0, 0, snapshots, 4, out _) != 0, "A Field without memory cannot be read as a topology.");
            }
            finally
            {
                Marshal.FreeHGlobal(snapshots);
                Check(release(host));
            }
        }
        finally { NativeLibrary.Free(library); }
    }

    // Add Node ▸ Field ▸ ◇ name lists exactly the Fields of the document's Field graph.
    // Unreal acceptance (Libra.Runtime.WorldField): the Crystal and Aura
    // packages plus their CPU system ids, one "name lfxp-file system-guid" per line.
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated fixture directory.");
        Directory.CreateDirectory(directory);
        var lines = new List<string>();
        foreach (var (name, graph, system) in new[] { ("crystal", Crystal(), "Crystal"), ("aura", Aura(), "Aura") })
        {
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
            lines.Add($"{name} {name}.lfxp {graph.Nodes.Single(node => node.Name == system).Id:D}");
        }
        File.WriteAllLines(Path.Combine(directory, "world-field.txt"), lines);
    }

    private static void VerifyCatalog(GraphSnapshot document)
    {
        var graph = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        graph.InitializeFromSnapshot(document);
        Require(graph.WorldFieldNames().SequenceEqual(["Ki", "Pull"]), "The workspace lists the Field graph's names: " + string.Join(", ", graph.WorldFieldNames()));
        var entries = LiberaFx.ViewModels.Graph.NodeCatalogViewModel.BuildEntries(graph, null, null)
            .Where(entry => entry.Preset?.Kind == LiberaFx.ViewModels.Graph.NamedNodePreset.Field).ToArray();
        Require(entries.Select(entry => entry.Name).SequenceEqual(["◇ Ki", "◇ Pull"]) && entries.All(entry => !entry.CanCreate),
            "Add Node shows ◇ entries per Field, unavailable outside a CPU stage.");
        try { graph.CreateWorldFieldNode("Missing"); throw new InvalidOperationException("An unknown Field was placed."); }
        catch (InvalidOperationException error) when (error.Message.Contains("not in this effect's Field graph", StringComparison.Ordinal)) { }
    }

    private static bool Near(double value, double expected) => Math.Abs(value - expected) < 1e-9;

    // Crystal: publishes "Pull" (tag Libra.Attractor, radius 10, strength 2) and
    // collects "Ki" particles within 4.5. Its one particle records the Ki field.
    private static GraphSnapshot Crystal()
    {
        var system = System("Crystal", (_, _, _, _) => { }, (update, output, nodes, edges) =>
        {
            var field = Node("CpuParticleWorldField", Parameter("field", "string", "Ki"));
            var rgba = Node("ComposeVector4");
            var color = Node("Vector4ToColor");
            nodes.AddRange([field, rgba, color]);
            edges.AddRange([new(field.Id, rgba.Id, "r", "influence"), new(field.Id, rgba.Id, "g", "inside"),
                new(field.Id, rgba.Id, "b", "distance"), new(field.Id, rgba.Id, "a", "count"),
                new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        });
        var graph = new GraphSnapshot([system], []);
        graph = WithField(graph, Field("WorldFieldPublishAttractor", "Pull", ["Libra.Attractor"], ("radius", 10d), ("strength", 2d)));
        return WithField(graph, Field("WorldFieldCollectParticles", "Ki", ["Ki"], ("radius", 4.5d)));
    }

    // Aura: the effect is tagged Ki; it collects attractors and records the force.
    private static GraphSnapshot Aura()
    {
        var system = System("Aura", (spawn, output, nodes, edges) =>
        {
            var id = Node("CpuParticleId");
            nodes.Add(id);
            var compose = Node("ScalarToVector3");
            var mask = Node("MultiplyVector3", Parameter("b", "vector3", new[] { 1d, 0, 0 }));
            nodes.AddRange([compose, mask]);
            edges.AddRange([new(id.Id, compose.Id, "a", "value"), new(compose.Id, mask.Id, "a"), new(mask.Id, output.Id, "position")]);
        }, (update, output, nodes, edges) =>
        {
            var field = Node("CpuParticleWorldField", Parameter("field", "string", "World"));
            var force = Node("BreakVector3");
            var rgba = Node("ComposeVector4");
            var color = Node("Vector4ToColor");
            nodes.AddRange([field, force, rgba, color]);
            edges.AddRange([new(field.Id, force.Id, "a", "force"), new(force.Id, rgba.Id, "r", "x"), new(force.Id, rgba.Id, "g", "y"),
                new(force.Id, rgba.Id, "b", "z"), new(field.Id, rgba.Id, "a", "influence"),
                new(rgba.Id, color.Id, "a", "value"), new(color.Id, output.Id, "color")]);
        }, burst: 2);
        var graph = WithField(new GraphSnapshot([system], []), Field("WorldFieldCollectFields", "World", ["Libra.Attractor"]));
        var container = GraphLayers.Find(graph, GraphLayer.Field)!;
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Ki"]) } : node).ToArray()
        };
    }

    private static GraphNodeSnapshot Field(string kind, string name, string[] tags, params (string Id, double Value)[] numbers)
    {
        var parameters = new List<NodeParameterSnapshot> { Parameter("fieldName", "string", name) };
        parameters.AddRange(numbers.Select(number => Parameter(number.Id, "float", number.Value)));
        var node = Node(kind);
        return node with { Parameters = GraphLayers.WithTags(parameters, tags) };
    }

    private static GraphSnapshot WithField(GraphSnapshot graph, GraphNodeSnapshot field)
    {
        graph = GraphLayers.Ensure(graph, GraphLayer.Field, out var container);
        var child = container.ChildGraph ?? new GraphSnapshot([], []);
        var updated = container with { ChildGraph = child with { Nodes = [.. child.Nodes, field] } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == container.Id ? updated : node).ToArray() };
    }

    // Points every World Field read at another Field name, or removes them (null).
    private static GraphSnapshot ReplaceFieldRead(GraphSnapshot graph, string? name)
    {
        GraphSnapshot Visit(GraphSnapshot current)
        {
            var reads = current.Nodes.Where(node => node.Kind.Value == "CpuParticleWorldField").Select(node => node.Id).ToHashSet();
            return current with
            {
                Nodes = current.Nodes.Where(node => name is not null || !reads.Contains(node.Id)).Select(node =>
                    reads.Contains(node.Id) ? node with { Parameters = [Parameter("field", "string", name!)] }
                        : node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node).ToArray(),
                Connections = name is null ? current.Connections.Where(edge => !reads.Contains(edge.SourceNodeId)).ToArray() : current.Connections
            };
        }
        return Visit(graph);
    }

    private delegate void StageEdit(GraphNodeSnapshot stage, GraphNodeSnapshot output, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges);

    private static GraphNodeSnapshot System(string name, StageEdit spawnEdit, StageEdit updateEdit, int burst = 1)
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", burst)) with
        {
            Name = name, ChildGraph = CpuParticleSchema.CreateChild(Definition("CpuParticle").Kind)
        };
        var child = system.ChildGraph!;
        GraphNodeSnapshot Edit(GraphNodeSnapshot stage, StageEdit edit, string[] replaced)
        {
            var graph = stage.ChildGraph!;
            var output = graph.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            var nodes = graph.Nodes.ToList();
            var edges = graph.Connections.Where(edge => !(edge.TargetNodeId == output.Id && replaced.Contains(edge.TargetPortId))).ToList();
            edit(stage, output, nodes, edges);
            return stage with { ChildGraph = graph with { Nodes = nodes, Connections = edges } };
        }
        return system with
        {
            ChildGraph = child with
            {
                Nodes = child.Nodes.Select(node => CpuParticleSchema.Name(node.Kind) switch
                {
                    "CpuParticleSpawn" => Edit(node, spawnEdit, ["position", "velocity"]),
                    "CpuParticleUpdate" => Edit(node, updateEdit, ["color", "position", "velocity"]),
                    "CpuParticleSpriteDraw" => node with { Parameters = [Parameter("assetPath", "string", "builtin:white")] },
                    _ => node
                }).ToArray()
            }
        };
    }

    private static void Expect(Action action, string fragment)
    {
        try { action(); }
        catch (InvalidDataException error) when (error.Message.Contains(fragment, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Expected an error containing: " + fragment);
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.TypeName == name);
    private static GraphNodeSnapshot Node(string name, params NodeParameterSnapshot[] parameters)
    {
        var definition = Definition(name);
        return new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
            Parameters: parameters.Length == 0 ? null : parameters);
    }
    private static NodeParameterSnapshot Parameter<T>(string id, string type, T value) => new(id, type, JsonSerializer.SerializeToElement(value));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native world field operation failed: " + result);

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    private struct EffectFrame
    {
        public ulong Host;
        public double Time, Delta;
        public int Result;
        public uint Reserved;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetWorld(ulong host, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateWorld(uint maximumEffects, uint workers, out ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceWorld(ulong world, [In, Out] EffectFrame[] frames, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseWorld(ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FieldRead(ulong host, uint field, uint first, nint output, uint capacity, out uint written);
}
