using LiberaFx.Services.Assets;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Tests;

// World Field (#82 W2): Fields span every effect in one EffectWorld. The
// A pair of effects: a Crystal publishes an attractor and collects nearby
// Ki-tagged particles; an Aura (tagged Ki) collects attractors and reads the pull.
internal static partial class WorldFieldTests
{
    public static void Run()
    {
        Require(Definition("CpuParticleWorldFieldScalar").IsInternalRuntime && Definition("CpuParticleWorldFieldVec3").IsInternalRuntime &&
            !Definition("CpuParticleWorldField").IsInternalRuntime, "World Field is an author node lowered to hidden runtime reads.");
        Require(Definition("WorldFieldCollectParticles").Layers.SequenceEqual(["field", "localField"]) &&
            !GraphLayers.Allows(Definition("WorldFieldPublishAttractor"), GraphLayer.Effect) &&
            !GraphLayers.Allows(Definition("CpuParticleWorldField"), GraphLayer.Field), "Field nodes live only in the Field Graph.");

        var crystal = Crystal();
        // The Aura is drawn at its owner (Owner Matrix -> Draw Matrix), which the host sets 3 units along +X:
        // its particles (1,0,0) and (2,0,0) are at world x = 4 and 5. (The Pebble uses a Transform node.)
        var aura = OwnerPlaced(Aura());
        GraphValidator.ValidateDocument(crystal);
        GraphValidator.ValidateDocument(aura);
        var crystalPackage = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(crystal));
        var auraPackage = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(aura));
        Require(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(crystal)).CpuPrograms.SequenceEqual(crystalPackage.CpuPrograms), "World Field lowering is deterministic.");
        Require(BitConverter.ToUInt32(crystalPackage.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage && BitConverter.ToUInt32(auraPackage.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage,
            "Effects with Fields or tags carry the CPU package.");

        // No Field Graph and no tags: the same package version with an empty Field table.
        var plain = GraphLayers.StripLayers(crystal);
        plain = plain with { Nodes = plain.Nodes.Select(node => node with { Parameters = GraphLayers.WithTags(node.Parameters, []) }).ToArray() };
        plain = ReplaceFieldRead(plain, null);
        Require(BitConverter.ToUInt32(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(plain)).CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage, "Effects without Fields use the same CPU package version.");

        Expect(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(ReplaceFieldRead(crystal, "Missing"))), "not in this effect's World Field graph");
        Expect(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(ReplaceFieldRead(GraphLayers.StripLayers(crystal), "Ki"))), "World Field graph is empty");
        Expect(() => WorldFieldTable.Extract(WithField(crystal, Field("WorldFieldCollectParticles", "Untagged", []))), "choose at least one tag");
        Expect(() => WorldFieldTable.Extract(WithField(crystal, Field("WorldFieldCollectParticles", "Ki", ["Ki"]))), "unique");
        GpuReads();
        GpuSources();
        VerifyWindFarApart(PreviewNativeLibrary.ResolveLibraryPath());
        VerifyTooLargeToLinger(PreviewNativeLibrary.ResolveLibraryPath());
        VerifyWindAgesWithoutEffects(PreviewNativeLibrary.ResolveLibraryPath());

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var setOwner = Export<SetOwner>("libera_spawnable_host_set_owner_matrix");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");
            var createWorld = Export<CreateWorld>("libera_effect_world_create");
            var advanceWorld = Export<AdvanceWorld>("libera_effect_world_advance");
            var releaseWorld = Export<ReleaseWorld>("libera_effect_world_release");
            var crystalBytes = SpawnableGroupPackageBinary.Serialize(crystalPackage);
            var auraBytes = SpawnableGroupPackageBinary.Serialize(auraPackage);
            Check(create(crystalBytes, (ulong)crystalBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var crystalHost));
            Check(create(auraBytes, (ulong)auraBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var auraHost));
            Check(createWorld(8, 0, out var world));
            var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
            try
            {
                Check(setOwner(auraHost, [1, 0, 0, 3, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]));
                var frames = new EffectFrame[2];
                for (var step = 0; step < 3; ++step)
                {
                    var time = step * .1;
                    var delta = step == 0 ? 0 : .1;
                    frames[0] = new EffectFrame { Host = crystalHost, Time = time, Delta = delta };
                    frames[1] = new EffectFrame { Host = auraHost, Time = time, Delta = delta };
                    Check(advanceWorld(world, frames, 2, frames.Max(entry => entry.Delta)));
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
                        return Enumerable.Range(0, 4).Select(lane => CpuParticleSnapshotLayout.Lane(memory, 3 + lane)).ToArray();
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

                // #144 stage 5: the same exchange a million units away. Each effect's origin O is its owner's position,
                // the World Field origin F the first effect's O; Field data crosses with O - F in double, so both effects
                // see the same values bit for bit.
                // An effect that reads no Owner Matrix always sits at the world origin, so the far Crystal is drawn at its
                // owner, like the Aura.
                var farCrystalBytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(OwnerPlaced(crystal))));
                Check(create(farCrystalBytes, (ulong)farCrystalBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var farCrystal));
                Check(create(auraBytes, (ulong)auraBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var farAura));
                Check(createWorld(8, 0, out var farWorld));
                try
                {
                    const double distant = 1e6;
                    Check(setOwner(farCrystal, [1, 0, 0, distant, 0, 1, 0, -distant, 0, 0, 1, distant / 2, 0, 0, 0, 1]));
                    Check(setOwner(farAura, [1, 0, 0, distant + 3, 0, 1, 0, -distant, 0, 0, 1, distant / 2, 0, 0, 0, 1]));
                    var farFrames = new EffectFrame[2];
                    for (var step = 0; step < 3; ++step)
                    {
                        farFrames[0] = new EffectFrame { Host = farCrystal, Time = step * .1, Delta = step == 0 ? 0 : .1 };
                        farFrames[1] = new EffectFrame { Host = farAura, Time = step * .1, Delta = step == 0 ? 0 : .1 };
                        Check(advanceWorld(farWorld, farFrames, 2, farFrames.Max(entry => entry.Delta)));
                        Check(farFrames[0].Result);
                        Check(farFrames[1].Result);
                    }
                    Require(Color(farCrystal, crystal, "Crystal", 1).SequenceEqual(ki) &&
                            Color(farAura, aura, "Aura", 1).SequenceEqual(near) && Color(farAura, aura, "Aura", 2).SequenceEqual(far),
                        "World Field exchange 1e6 away must equal the exchange at the origin bit for bit.");
                }
                finally
                {
                    Check(releaseWorld(farWorld));
                    Check(release(farCrystal));
                    Check(release(farAura));
                }

                // #92: a GPU source's points are in its simulation space; its Draw Matrix places them. A spark at
                // (0.5, 0, 0) drawn 3 along +X is 3.5 from the Crystal.
                var sparkBytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(GpuKi())));
                Check(create(sparkBytes, (ulong)sparkBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var sparkHost));
                try
                {
                    var setSource = Export<SetGpuSource>("libera_spawnable_host_set_gpu_field_source");
                    var setSourceDraw = Export<SetGpuSourceDraw>("libera_spawnable_host_set_gpu_field_source_draw_matrix");
                    double[] placed = [1, 0, 0, 3, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
                    Require(setSourceDraw(sparkHost, 5, placed) != 0, "A GPU source must be registered before it is placed.");
                    Check(setSource(sparkHost, 5, ["Ki.Spark"], 1, [.5, 0, 0], [7], 1));
                    Check(setSourceDraw(sparkHost, 5, placed));
                    for (var step = 0; step < 3; ++step)
                    {
                        frames[0] = new EffectFrame { Host = crystalHost, Time = .3 + step * .1, Delta = .1 };
                        frames[1] = new EffectFrame { Host = sparkHost, Time = step * .1, Delta = step == 0 ? 0 : .1 };
                        Check(advanceWorld(world, frames, 2, frames.Max(entry => entry.Delta)));
                        Check(frames[0].Result);
                        Check(frames[1].Result);
                    }
                    var spark = Color(crystalHost, crystal, "Crystal", 1);
                    Require(Near(spark[0], 1 - 3.5 / 4.5) && Near(spark[2], 3.5),
                        $"The Crystal sees the GPU spark through its Draw Matrix, 3.5 away: {string.Join(", ", spark)}");
                }
                finally { Check(release(sparkHost)); }

                // Advanced on its own (outside an EffectWorld) a host sees an empty world.
                Check(Export<Advance>("libera_spawnable_host_advance")(auraHost, .3, .1));
                var alone = Color(auraHost, aura, "Aura", 1);
                Require(alone[0] == 0 && alone[3] == 0, $"Outside an EffectWorld nothing is collected: {string.Join(", ", alone)}");

                // W6-1: a GPU-only Crystal (no CPU systems) still collects Ki and packs it for its GPU particles.
                var gpuGraph = WithGpuReader(crystal);
                gpuGraph = gpuGraph with { Nodes = gpuGraph.Nodes.Where(node => !CpuParticleSchema.IsContainer(node.Kind)).ToArray() };
                var gpuBytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(gpuGraph)));
                Check(create(gpuBytes, (ulong)gpuBytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var gpuHost));
                try
                {
                    var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");
                    for (var step = 0; step < 3; ++step)
                    {
                        frames[0] = new EffectFrame { Host = gpuHost, Time = 1 + step * .1, Delta = step == 0 ? 0 : .1 };
                        frames[1] = new EffectFrame { Host = auraHost, Time = 1 + step * .1, Delta = step == 0 ? 0 : .1 };
                        Check(advanceWorld(world, frames, 2, frames.Max(entry => entry.Delta)));
                        Check(frames[0].Result);
                    }
                    Check(gpuData(gpuHost, new byte[16], 0, -1, null, 0, out var size));
                    var words = new uint[size];
                    Check(gpuData(gpuHost, new byte[16], 0, -1, words, size, out _));
                    float F(uint word) => BitConverter.Int32BitsToSingle((int)word);
                    Require(size > 32 && words[0] == 0x3146574Cu && words[1] == 2, $"The GPU-only effect packs its two Fields ({size} words).");
                    var kiBase = 32 + 24 * 1; // Ki is the second Field (Pull, Ki)
                    Require(words[kiBase] == 1 && words[kiBase + 4] == 2 && F(words[kiBase + 3]) == 4.5f, "Ki holds both Aura particles, radius 4.5.");
                    var xs = new[] { F(words[words[kiBase + 5]]), F(words[words[kiBase + 5] + 4]) }.Order().ToArray();
                    Require(xs.SequenceEqual([4f, 5f]), $"Ki's points are in world space: {string.Join(", ", xs)}");
                    uint none = 0;
                    Check(gpuData(auraHost, new byte[16], 0, -1, null, 0, out none));
                    Require(none == 0, "An effect whose GPU particles read no Field packs nothing.");
                }
                finally { Check(release(gpuHost)); }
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
        Tethers();
        Writes();
        Kinds();
        LineVelocity();
        Bake();
        Sdf();
        PointSetShapes();
        FluidFields();
        FluidPushing();
        FluidPushingCards();
        LargeFrame();
        FieldSamples();
        ActorFields();
        GroupsPublishOnce();
        TaggedPointSetIsFound();
        PlacedPointSet();
        PlacedDerivedFields();
        PlacedFieldTables();
        PlacedFieldsPlay();
        FieldNumbers();
        PlacedGpuSources();
        PointSetScopes();
        ConstraintFieldScopes();
        Console.WriteLine("World Field: Field table, lowering, CPU package (systems placed by their Draw Matrix), empty Field table without Fields, the exchange between two effects and the Field memory and topology, published Field shapes / pushes / time / physics, external shapes, queries, Field kinds (Composite, Procedural, Derived, Simulation, Fluid) and the explosion, implode-then-explode, plasma ball, actor swarm (shape strength, Channels, Push Around, ignored effects), noise sphere, vortex puff, web lines and fluid carry samples, and Bake (LFBK, baked Simulation Field playback) passed.");
    }

    // W4: the FieldTethers sample. Its Field "Swallowed" remembers the debris that came within 2.5 of
    // the center; the Topology Graph draws Radial tethers from the center to what it holds.
    private static void Tethers()
    {
        var graph = BundledSamples.Open("FieldTethers");
        GraphValidator.ValidateDocument(graph);
        var table = WorldFieldTable.Extract(graph);
        var index = table.Find("Swallowed");
        Require(index >= 0 && table.Fields[index].Memory && table.Fields[index].Forget == .3, "Swallowed remembers what comes in.");
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        Require(BitConverter.ToUInt32(package.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage, "Field memory travels in the CPU package.");
        using (var scene = JsonDocument.Parse(package.RootRenderConfiguration))
        {
            var ribbon = scene.RootElement.GetProperty("cpuParticles").EnumerateArray().Single(node => node.TryGetProperty("kind", out var ribbonKind_) && ribbonKind_.GetString() == "ribbon")
                .GetProperty("ribbon");
            var topology = ribbon.GetProperty("topology");
            Require(ribbon.GetProperty("sourceKind").GetString() == "field" && ribbon.GetProperty("field").GetInt32() == index &&
                topology.GetProperty("rule").GetString() == "radial" && topology.GetProperty("maxParticles").GetInt32() == 512 &&
                topology.GetProperty("center").EnumerateArray().All(value => value.GetDouble() == 0) &&
                topology.GetProperty("tailWidth").GetDouble() == .3,
                "Ribbon renderer ◆Tethers draws the Field's captured particles with the Radial rule: " + ribbon);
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
        Expect(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Edit(node => node with { Parameters = [.. node.Parameters!.Where(p => p.Id != "memory")] }))),
            "does not remember");
        Expect(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(Edit(node => node, dropRule: true))), "put a Trail, Chain or Radial");

        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var read = Export<FieldRead>("libera_spawnable_host_cpu_field_read");
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            var snapshots = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size * 512);
            try
            {
                (ulong Id, double X, double Y, double Z)[] Captured()
                {
                    Check(read(host, new byte[16], 0, (uint)index, 0, snapshots, 512, out var written));
                    return Enumerable.Range(0, (int)written).Select(i => ((ulong)Marshal.ReadInt64(snapshots, i * CpuParticleSnapshotLayout.Size),
                        CpuParticleSnapshotLayout.Lane(snapshots + i * CpuParticleSnapshotLayout.Size, 0),
                        CpuParticleSnapshotLayout.Lane(snapshots + i * CpuParticleSnapshotLayout.Size, 1),
                        CpuParticleSnapshotLayout.Lane(snapshots + i * CpuParticleSnapshotLayout.Size, 2))).ToArray();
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
                Check(read(host, new byte[16], 0, (uint)index, 100000, snapshots, 4, out var none));
                Require(none == 0, "Reading past the end returns nothing.");
                Require(read(host, new byte[16], 0, 0, 0, snapshots, 4, out _) != 0, "A Field without memory cannot be read as a topology.");
            }
            finally
            {
                Marshal.FreeHGlobal(snapshots);
                Check(release(host));
            }
        }
        finally { NativeLibrary.Free(library); }
    }

    // Add Node ▸ Field ▸ ◇ name lists exactly the Fields of the document's Field Graph.
    // Unreal acceptance (Tests/Engines/world_field.py): the Crystal and Aura
    // packages plus their CPU system ids, one "name lfxp-file system-guid" per line.
    public static void WriteFixtures(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute NEW isolated fixture directory.");
        Directory.CreateDirectory(directory);
        var lines = new List<string>();
        // The Crystal also carries GPU particles reading Ki (W6-1): Unreal compares them with the CPU read.
        foreach (var (name, graph, system) in new[] { ("crystal", OwnerPlaced(WithGpuReader(WithKindFields(Crystal(), 0), kinds: true)), "Crystal"), ("aura", OwnerPlaced(Aura()), "Aura") })
        {
            // Unity binds each GPU Particle node by id (its billboard material).
            foreach (var gpu in graph.Nodes.Where(node => node.Kind.Value == "GpuParticle"))
                File.AppendAllText(Path.Combine(directory, "world-field-gpu.txt"), $"{name} {gpu.Id:D}" + Environment.NewLine);
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph))));
            lines.Add($"{name} {name}.lfxp {graph.Nodes.Single(node => node.Name == system).Id:D}");
        }
        File.WriteAllLines(Path.Combine(directory, "world-field.txt"), lines);
        // Field kinds on the GPU (docs/design/field-kinds.md): the Crystal's GPU particle Size y should read this Force x.
        File.WriteAllText(Path.Combine(directory, "world-field-kinds.txt"),
            KindsExpected().ToString("R", global::System.Globalization.CultureInfo.InvariantCulture) + Environment.NewLine);
        var centre = OwnerPlaced(Centre());
        File.WriteAllBytes(Path.Combine(directory, "field-centre.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(centre))));
        File.WriteAllText(Path.Combine(directory, "field-centre.txt"), $"{centre.Nodes.Single(node => node.Name == "Cpu").Id:D}" + Environment.NewLine);
        var collide = CollideField(out var falling);
        File.WriteAllBytes(Path.Combine(directory, "collide-field.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(collide)));
        File.WriteAllText(Path.Combine(directory, "collide-field.txt"), $"{falling:D}" + Environment.NewLine);
        var crate = CollideModel(out falling);
        File.WriteAllBytes(Path.Combine(directory, "collide-model.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(crate)));
        File.WriteAllText(Path.Combine(directory, "collide-model.txt"), $"{falling:D}" + Environment.NewLine);
        var reads = FieldReads(out var resting);
        File.WriteAllBytes(Path.Combine(directory, "field-reads.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(reads)));
        File.WriteAllText(Path.Combine(directory, "field-reads.txt"), $"{resting:D}" + Environment.NewLine);
        // #350 (liberafx_line_velocity_cost_tests): the same lines read by a Derived Field and by a Line Velocity Field.
        foreach (var velocity in new[] { false, true })
            File.WriteAllBytes(Path.Combine(directory, velocity ? "line-velocity.lfxp" : "line-derived.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(LineReader(velocity))));
        File.WriteAllBytes(Path.Combine(directory, "line-dropped.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(LineReader(false, heads: 24))));
        foreach (var crowded in new[] { false, true })
            File.WriteAllBytes(Path.Combine(directory, crowded ? "line-crowded.lfxp" : "line-carry.lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(LineCarry(crowded))));
        // W6-3 (Tests/Engines/gpu_field_readback.py): a plain Crystal and a GPU-only effect tagged Ki.Spark whose
        // particles stay at its origin; the Crystal collects them through GPU readback.
        var crystal = OwnerPlaced(Staying(Crystal()));
        File.WriteAllBytes(Path.Combine(directory, "crystal-plain.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(crystal))));
        var gpuKi = OwnerPlaced(GpuKi());
        File.WriteAllBytes(Path.Combine(directory, "gpu-ki.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(gpuKi))));
        // The GPU line names its GPU Particle node (Unity binds it by id).
        File.WriteAllLines(Path.Combine(directory, "gpu-field.txt"),
            [$"crystal crystal-plain.lfxp {crystal.Nodes.Single(node => node.Name == "Crystal").Id:D}",
             $"gpu gpu-ki.lfxp {gpuKi.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id:D}"]);
        // #377: the same through a placed effect: its GPU particles as a source, and its Particle Field over them.
        var placedGpu = PlacedGpuFixture();
        File.WriteAllBytes(Path.Combine(directory, "gpu-field-placed.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(placedGpu))));
        File.WriteAllText(Path.Combine(directory, "gpu-field-placed.txt"), $"placed gpu-field-placed.lfxp {placedGpu.Nodes.Single(node => node.Name == "Crystal").Id:D} " +
            string.Join(' ', PlacedGpuSystems(placedGpu).Select(id => id.ToString("D"))) + Environment.NewLine);
        WriteGatherFixture(directory);
        WriteNumbersFixture(directory);
        // Field glue (Tests/Engines/engine_fields.py): a Gust that always blows +y with physics, and a Pebble
        // reading the shapes tagged Libera.Hand that a Libera Field Source registers.
        // #100: the Pebble also carries the Spinner (Push Around) and a GPU particle reading the same Field (field-actor.txt).
        var pebble = OwnerPlaced(SpinnerWithGpu());
        File.WriteAllBytes(Path.Combine(directory, "gust.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(OwnerPlaced(Gust(("timeShape", 0d)))))));
        // The same that pushes once, and one that pushes around +y (Tests/Engines/field_push.py).
        File.WriteAllBytes(Path.Combine(directory, "gust-once.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(OwnerPlaced(Gust())))));
        File.WriteAllBytes(Path.Combine(directory, "gust-later.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(OwnerPlaced(
            Wired(Gust(), GraphLayers.FieldKind, "delay", [Node("Float", Parameter("value", "float", .5))], []))))));
        File.WriteAllBytes(Path.Combine(directory, "gust-box-later.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(OwnerPlaced(Gust(("delay", .5)))))));
        foreach (var (name, seconds) in new[] { ("gust-warm", .1), ("gust-past", 2d) }) // the burst lasts 0.25 s
            File.WriteAllBytes(Path.Combine(directory, name + ".lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(OwnerPlaced(Gust())) with { WarmupTime = seconds })));
        File.WriteAllBytes(Path.Combine(directory, "whirl.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(OwnerPlaced(Gust(("timeShape", 0d), ("forceMode", 2d)))))));
        File.WriteAllBytes(Path.Combine(directory, "pebble.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(pebble))));
        // An explosion whose wind stays in the air when its effect is gone (InteropGameApiTests.cpp).
        File.WriteAllBytes(Path.Combine(directory, "blast.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RouteFixtures.Explosion())));
        File.WriteAllLines(Path.Combine(directory, "field-glue.txt"),
            [$"gust gust.lfxp {Guid.Empty:D}", $"pebble pebble.lfxp {pebble.Nodes.Single(node => node.Name == "Pebble").Id:D}"]);
        File.WriteAllLines(Path.Combine(directory, "field-actor.txt"),
            [$"spinner {pebble.Nodes.Single(node => node.Name == "Spinner").Id:D}",
             $"gpu {pebble.Nodes.Single(node => node.Kind.Value == "GpuParticle").Id:D}"]);
        // Fluid Field (Tests/Engines/fluid_field.py): a Fluid 2D tagged Libera.Ink and a Fluid 3D tagged Libera.Smoke,
        // both read by this effect's Flow (Collect Libera Fluids); each fluid's grid must come back from the GPU.
        var fluids = FluidFieldFixture();
        File.WriteAllBytes(Path.Combine(directory, "fluid-fields.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(fluids))));
        File.WriteAllLines(Path.Combine(directory, "fluid-field.txt"),
            [$"fluids fluid-fields.lfxp {fluids.Nodes.Single(node => node.Name == "Leaf").Id:D}"]);
        WriteStoppingFluids(directory);
        WriteGpuFluids(directory); // #455
        WriteFlowMaps(directory);
        // #377: fluids of a placed effect, and GPU particles that read a placed effect's Field: name, file, Crystal, Outside, GPU Particle.
        var placedFluid = PlacedFluidFixture();
        File.WriteAllBytes(Path.Combine(directory, "fluid-field-placed.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(placedFluid))));
        File.WriteAllText(Path.Combine(directory, "fluid-field-placed.txt"), "placed fluid-field-placed.lfxp " +
            string.Join(' ', new[] { placedFluid.Nodes.Single(node => node.Name == "Crystal").Id, placedFluid.Nodes.Single(node => node.Name == "Outside").Id,
                placedFluid.Nodes.Where(EffectNodeSchema.IsEffect).SelectMany(node => node.ChildGraph!.Nodes).Single(inner => inner.Kind.Value == "GpuParticle").Id }
                .Select(id => id.ToString("D"))) + Environment.NewLine);
        // #191 (Tests/Engines/fluid_3d_drawn.py): a Fluid 3D pulled by a
        // World Field frame of over 4096 words.
        File.WriteAllBytes(Path.Combine(directory, "fluid-world-large.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(LargeFrameFluid()))));
        // #179 preview copies (Libera.Runtime.EditorConnection.PreviewMotionWorldFields, LiberaFxWssPreviewVerification,
        // package_preview_smoke): copies of one package share World Fields; the Leaf system's particles record the wind.
        var previewWind = PreviewWind();
        File.WriteAllBytes(Path.Combine(directory, "preview-wind.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(previewWind))));
        File.WriteAllText(Path.Combine(directory, "preview-wind.txt"), $"{previewWind.Nodes.Single(node => node.Name == "Leaf").Id:D}" + Environment.NewLine);
        // #187 (package_preview_smoke): the same wind with Linger; a preview that starts over must not feel the last run's.
        var previewLinger = PreviewWind(linger: 5);
        File.WriteAllBytes(Path.Combine(directory, "preview-linger.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(previewLinger))));
        File.WriteAllText(Path.Combine(directory, "preview-linger.txt"), $"{previewLinger.Nodes.Single(node => node.Name == "Leaf").Id:D}" + Environment.NewLine);
    }

    // The systems' particles stay where they spawn for 1000 s, not 1.5 s: on a busy machine a readback can take that long.
    internal static GraphSnapshot Staying(GraphSnapshot graph)
    {
        GraphNodeSnapshot Value(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) switch
        {
            "Float" => node with { Parameters = [Parameter("value", "float", 1000d)] },
            "FloatX3" => node with { Parameters = [Parameter("value", "vector3", new[] { 0d, 0, 0 })] },
            _ => node
        };
        GraphNodeSnapshot Stage(GraphNodeSnapshot node) => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn"
            ? node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(Value).ToArray() } } : node;
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value == "CpuParticle"
                ? node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(Stage).ToArray() } } : node).ToArray()
        };
    }

    // A GPU-only effect tagged Ki.Spark: four GPU particles that stay at the effect origin.
    private static GraphSnapshot GpuKi(string lifetime = "100", string update = "@Velocity = float3(0, 0, 0);")
    {
        var spawn = GpuDsl.Compile($"""
            @Position = float3(0, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = {lifetime};
            @Size = float2(1, 1);
            @Color = float4(1, 1, 1, 1);
            """, "spawn", KernelStage.Spawn);
        var kernel = GpuDsl.Compile(update, "update", KernelStage.Update);
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with { Capacity = 4, InitialBurst = 4, SpawnRate = 0, Kernels = [spawn, kernel] }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuSparks", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)),
                Parameter(WorldFieldTable.WriteParameter, "bool", true)],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 4)], [])));
        var graph = GraphLayers.Ensure(new GraphSnapshot([gpu], []), GraphLayer.Field, out var container);
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id == container.Id ? node with { Parameters = GraphLayers.WithTags(node.Parameters, ["Ki.Spark"]) } : node).ToArray()
        };
    }

    private static void VerifyCatalog(GraphSnapshot document)
    {
        var graph = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
        graph.InitializeFromSnapshot(document);
        Require(graph.WorldFieldNames().SequenceEqual(["Ki", "Pull"]), "The workspace lists the Field Graph's names: " + string.Join(", ", graph.WorldFieldNames()));
        var entries = LiberaFx.ViewModels.Graph.NodeCatalogViewModel.BuildEntries(graph, null, null)
            .Where(entry => entry.Preset?.Kind == LiberaFx.ViewModels.Graph.NamedNodePreset.Field).ToArray();
        Require(entries.Select(entry => entry.Name).SequenceEqual(["◇ Ki", "◇ Pull"]) && entries.All(entry => !entry.CanCreate),
            "Add Node shows ◇ entries per Field, unavailable outside a CPU stage.");
        try { graph.CreateWorldFieldNode("Missing"); throw new InvalidOperationException("An unknown Field was placed."); }
        catch (InvalidOperationException error) when (error.Message.Contains("not in this effect's World Field graph", StringComparison.Ordinal)) { }
    }

    // #144: VM values are binary32.
    private static bool Near(double value, double expected) => Math.Abs(value - expected) < 1e-6 * Math.Max(1, Math.Abs(expected));

    // W6-1: GPU particles read Fields of the effect's Field Graph like the CPU World Field node.
    private static void GpuReads()
    {
        var kernel = GpuDsl.Compile("@Velocity = worldField(\"Pull:force\", @Position);", "update", KernelStage.Update);
        var read = kernel.Nodes.Single(node => node.Op == GpuOp.WorldField);
        Require(read.Resource == "Pull" && read.ComponentIndex == 10 && read.Type == GpuType.Float3, "worldField parses a Field and an output.");
        Require(GpuDsl.Emit(kernel).Text.Contains("worldField(\"Pull:force\", ", StringComparison.Ordinal), "worldField prints back.");
        // #521: a third argument skips the search, and the text keeps it.
        var skipped = GpuDsl.Compile("@Velocity = worldField(\"Pull:force\", @Position, @Age > 1.0);", "update", KernelStage.Update);
        Require(skipped.Nodes.Single(node => node.Op == GpuOp.WorldField).Inputs.Count == 2 && GpuDsl.Emit(skipped).Text is var text &&
            GpuDsl.Emit(GpuDsl.Compile(text, "update", KernelStage.Update)).Text == text && GpuCompiler.Validate(new GpuEditorState().Program with { Kernels = [skipped], WorldFields = ["Pull"] }).All(item => item.Code != "Type"),
            "worldField takes a Bool that skips the read, and prints it back.");
        try { GpuDsl.Compile("@Velocity = worldField(\"Pull:force\", @Position, 1.0);", "update", KernelStage.Update); throw new InvalidOperationException("A number is no Bool."); }
        catch (GpuValidationException error) when (error.Diagnostics.Any(d => d.Message.Contains("must be a Bool", StringComparison.Ordinal))) { }
        var influence = GpuDsl.Compile("@Rotation = worldField(\"Ki\", @Position);", "update", KernelStage.Update)
            .Nodes.Single(node => node.Op == GpuOp.WorldField);
        Require(influence.ComponentIndex == 0 && influence.Type == GpuType.Float, "A bare Field name reads its influence.");
        try { GpuDsl.Compile("@Rotation = worldField(\"Ki:speed\", @Position);", "update", KernelStage.Update); throw new InvalidOperationException("An unknown output parsed."); }
        catch (GpuValidationException error) when (error.Diagnostics.Any(d => d.Message.Contains("worldField needs", StringComparison.Ordinal))) { }

        var graph = WithGpuReader(Crystal());
        var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
        Require(BitConverter.ToUInt32(package.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage, "GPU Field reads carry the CPU package (Field flags).");
        var gpu = GpuParticleEditorService.ReadState(graph.Nodes.Single(node => node.KindDomain == "GpuParticle")).Program;
        var compiled = GpuCompiler.Compile(gpu with { WorldFields = ["Pull", "Ki"] });
        var instruction = compiled.RegisterKernels.SelectMany(k => k.Instructions).First(i => i.Opcode == GpuInstructionOpcode.WorldField);
        Require(instruction.Aux == 1 && compiled.WorldFields.SequenceEqual(["Pull", "Ki"]), "A World Field read lowers to its index in the Field table.");
        Require(GpuCompiler.Validate(gpu with { WorldFields = ["Pull"] }).Any(d => d.Code == "WorldFieldReference"),
            "A read of a Field outside the table is rejected.");
        Expect(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(WithGpuReader(GraphLayers.StripLayers(Crystal())))), "World Field graph is empty");

        // A GPU-only effect still gets a CPU world (no systems) that collects and packs the Field.
        var gpuOnly = graph with { Nodes = graph.Nodes.Where(node => !CpuParticleSchema.IsContainer(node.Kind)).ToArray() };
        var gpuOnlyPackage = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(gpuOnly));
        Require(BitConverter.ToUInt32(gpuOnlyPackage.CpuPrograms.AsSpan(0, 4)) == LiberaFx.Models.FormatVersions.CpuParticlePackage && BitConverter.ToInt32(gpuOnlyPackage.CpuPrograms.AsSpan(4, 4)) == 0,
            "A GPU-only effect carries a CPU package with no systems.");
    }

    // W6-3: tagged GPU particle systems are World Field sources through GPU readback.
    private static void GpuSources()
    {
        static global::System.Text.Json.Nodes.JsonNode? Source(GraphSnapshot graph)
        {
            var package = SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(graph));
            return global::System.Text.Json.Nodes.JsonNode.Parse(package.RootGpuPrograms)!["programs"]![0]!["delivery"]!["fieldSource"];
        }
        // The Aura effect is tagged Ki: its GPU particles publish Ki.
        var aura = Source(WithGpuSystem(Aura(), []));
        Require(aura is not null && aura["tags"]!.AsArray().Select(tag => (string)tag!).SequenceEqual(["Ki"]) &&
            (double)aura["cell"]! == 0.5 && (int)aura["slots"]! == GpuFieldReadback.Slots, "A GPU system of a tagged effect is a Field source.");
        // Node tags join the effect's; an untagged system in an untagged effect is not a source (zero cost).
        var own = Source(WithGpuSystem(Aura(), ["Libera.Debris"], cell: 2));
        Require(own!["tags"]!.AsArray().Select(tag => (string)tag!).SequenceEqual(["Ki", "Libera.Debris"]) && (double)own["cell"]! == 2,
            "A GPU system's own tags join the effect's.");
        Require(Source(WithGpuSystem(Crystal(), [])) is null, "An untagged GPU system reads nothing back.");
        Require(Source(WithGpuSystem(Aura(), ["Libera.Debris"], write: false)) is null,
            "A tagged GPU system with Write to World Field off (the default) is not a source.");
        Expect(() => SpawnableGroupPackage.Compile(RibbonTestGraphs.Direct(WithGpuSystem(Aura(), [], cell: 0))), "Field readback cell");

        // The editor badge counts this document's GPU systems a collector would read back.
        var crystal = WithGpuSystem(Crystal(), ["Ki.Spark"]);
        var collector = GraphLayers.Find(crystal, GraphLayer.Field)!.ChildGraph!.Nodes.Single(node => node.Kind.Value == "WorldFieldCollectParticles");
        Require(GpuFieldReadback.Sources(crystal, collector).Count == 0, "Exclude this effect skips the document's own GPU systems.");
        var including = collector with { Parameters = [.. collector.Parameters!.Where(p => p.Id != "excludeSelf"), Parameter("excludeSelf", "bool", false)] };
        Require(GpuFieldReadback.Sources(crystal, including).Count == 1, "A collector that includes this effect reads its Ki.Spark GPU system back.");
        Require(GpuFieldReadback.Sources(WithGpuSystem(Crystal(), ["Libera.Debris"]), including).Count == 0, "Other tags are not read back.");
        Require(GpuFieldReadback.TransferBytes == 16 + 1024 * 20, "One readback is the 1024-slot table.");
        var gpuKi = Source(GpuKi());
        Require(gpuKi is not null && gpuKi["tags"]!.AsArray().Select(tag => (string)tag!).SequenceEqual(["Ki.Spark"]), "A GPU-only tagged effect is a Field source.");
    }

    private static GraphSnapshot WithGpuSystem(GraphSnapshot graph, string[] tags, double cell = 0.5, bool write = true)
    {
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with { Capacity = 64 }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuSparks", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: GraphLayers.WithTags([new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json)),
                Parameter(GpuFieldReadback.CellParameterId, "float", cell), Parameter(WorldFieldTable.WriteParameter, "bool", write)], tags),
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
        return graph with { Nodes = [.. graph.Nodes, gpu] };
    }

    // GPU particles at the effect origin write Ki's influence, inside, distance and count to Color,
    // as the Crystal's CPU particle does, and Ki's nearest point x to Size.x.
    // kinds: Size y also records Kinds' Force x (WithKindFields, the engine fixture).
    private static GraphSnapshot WithGpuReader(GraphSnapshot graph, bool kinds = false) => WithGpuReader(graph, "0", """
            @Color = float4(worldField("Ki", @Position), worldField("Ki:inside", @Position), worldField("Ki:distance", @Position), worldField("Ki:count", @Position));
            """ + (kinds ? "@Size = float2(worldField(\"Ki:nearest\", @Position).x, worldField(\"Kinds:force\", @Position).x);"
                : "@Size = float2(worldField(\"Ki:nearest\", @Position).x, 1);"));

    private static GraphSnapshot WithGpuReader(GraphSnapshot graph, string x, string reads)
    {
        var spawn = GpuDsl.Compile($"""
            @Position = float3({x}, 0, 0);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 100;
            @Size = float2(1, 1);
            @Color = float4(0, 0, 0, 0);
            """, "spawn", KernelStage.Spawn);
        var update = GpuDsl.Compile(reads, "update", KernelStage.Update);
        var state = new GpuEditorState();
        state = state with
        {
            ResourceAssetPaths = state.Program.Resources.ToDictionary(r => r.Id, _ => "builtin:white"),
            Program = state.Program with { Capacity = 4, InitialBurst = 1, SpawnRate = 0, Kernels = [spawn, update] }
        };
        var definition = Definition("GpuParticle");
        var id = Guid.NewGuid();
        // One particle from the emission graph (the host emits for Unreal's root GPU particles).
        var gpu = RenderGraphSchema.WithDefault(new GraphNodeSnapshot(id, definition.Kind, "GpuKi", 0, 0, definition.PortType, definition.PortCategory,
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))],
            ChildGraph: new GraphSnapshot([ParticleEmission.Create(id, 0, 1)], [])));
        return graph with { Nodes = [.. graph.Nodes, gpu] };
    }

    // Crystal: publishes "Pull" (tag Libera.Attractor, radius 10, strength 2) and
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
        graph = WithField(graph, Field("WorldFieldPublishAttractor", "Pull", ["Libera.Attractor"], ("radius", 10d), ("strength", 2d)));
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
        var graph = WithField(new GraphSnapshot([system], []), Field("WorldFieldCollectFields", "World", ["Libera.Attractor"]));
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

    internal delegate void StageEdit(GraphNodeSnapshot stage, GraphNodeSnapshot output, List<GraphNodeSnapshot> nodes, List<GraphConnectionSnapshot> edges);

    // #92: World Fields place a system by its Draw Matrix, as rendering does; nothing places an effect implicitly.
    internal static GraphSnapshot Placed(GraphSnapshot graph, string system, double x)
    {
        var target = graph.Nodes.Single(node => node.Name == system);
        var matrix = Node("Transform", Parameter("position", "vector3", new[] { x, 0d, 0 }));
        return graph with { Nodes = [.. graph.Nodes, matrix], Connections = [.. graph.Connections, new(matrix.Id, target.Id, "drawMatrix", "value")] };
    }

    // Engine fixtures: every particle system is drawn (and so placed in World Fields) at its owner, through
    // one Owner Matrix wired to each Draw Matrix. Fields and attractors of the Field Graph stay at effect
    // world's origin.
    internal static GraphSnapshot OwnerPlaced(GraphSnapshot graph)
    {
        var systems = graph.Nodes.Where(node => node.Kind.Value is "CpuParticle" or "GpuParticle").ToArray();
        if (systems.Length == 0) return graph;
        var owner = Node("OwnerMatrix");
        return graph with
        {
            Nodes = [.. graph.Nodes, owner],
            Connections = [.. graph.Connections.Where(edge => !(edge.TargetPortId == "drawMatrix" && systems.Any(s => s.Id == edge.TargetNodeId))),
                .. systems.Select(system => new GraphConnectionSnapshot(owner.Id, system.Id, "drawMatrix", "value"))]
        };
    }

    internal static GraphNodeSnapshot System(string name, StageEdit spawnEdit, StageEdit updateEdit, int burst = 1)
    {
        var system = Node("CpuParticle", Parameter("rate", "float", 0d), Parameter("burst", "int", burst),
            Parameter(WorldFieldTable.WriteParameter, "bool", true)) with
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

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetGpuSource(ulong host, uint source,
        [MarshalAs(UnmanagedType.LPArray, ArraySubType = UnmanagedType.LPStr)] string[] tags, uint tagCount, double[] points, ulong[] ids, uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetGpuSourceDraw(ulong host, uint source, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetOwner(ulong host, double[] values);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateWorld(uint maximumEffects, ulong workerThreads, out ulong world); // #251: 0 = one thread
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceWorld(ulong world, [In, Out] EffectFrame[] frames, uint count, double worldDelta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReleaseWorld(ulong world);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GpuData(ulong host, byte[] container, ulong instanceId, int step, uint[]? output, uint capacity, out uint words);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int FieldRead(ulong host, byte[] container, ulong instanceId, uint field, uint first, nint output, uint capacity, out uint written);
}
