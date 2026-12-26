using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #140 GPU particles and GPU topologies as Point Set sources (docs/design/gpu-point-set-sources.md): the compile side
// (sources, CPU readers, the package's kinds 9/10, the GPU program's pointSetPublishes and its publish-only topology),
// the native side (the reserved regions, the C ABI readback hand-off) and the reference region (Core's twin of the
// shaders) installed and read through the C# twin of PointSet.lsl.
internal static class GpuPointSetSourceTests
{
    private static GraphSnapshot CountedByCopy(GraphSnapshot graph, string domain)
    {
        var copy = graph.Nodes.Single(node => node.Name == ParticleSamples.GpuPointSetCopy);
        var stage = ParticleEmission.Stage(copy.ChildGraph)!;
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(PointSetCountBinding.Kind))!;
        var count = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Points", 0, 0, definition.PortType, definition.PortCategory, Parameters:
            [new("pointSet", "string", JsonSerializer.SerializeToElement(ParticleSamples.GpuPointSetLines)), new("domain", "string", JsonSerializer.SerializeToElement(domain))]);
        var counted = stage with { ChildGraph = stage.ChildGraph! with { Nodes = [.. stage.ChildGraph!.Nodes, count] } };
        var changed = copy with { ChildGraph = copy.ChildGraph! with { Nodes = copy.ChildGraph!.Nodes.Select(node => node.Id == stage.Id ? counted : node).ToArray() } };
        return graph with { Nodes = graph.Nodes.Select(node => node.Id == copy.Id ? changed : node).ToArray() };
    }

    public static void Run()
    {
        var graph = ParticleSamples.GpuPointSetSources();
        var table = PointSetTable.Extract(graph);
        var points = table.IndexOf(ParticleSamples.GpuPointSetPoints);
        var lines = table.IndexOf(ParticleSamples.GpuPointSetLines);
        Require(points >= 0 && lines >= 0 && table.Sets[points].ParticleSystem == ParticleSamples.GpuPointSetSwarm &&
            table.Sets[lines].TopologyRoute is { Gpu: true, Rule: "chain" }, "Particle Points name a GPU system; Topology Points a topology of GPU particles.");
        Require(table.Sets[points].CpuRead && !table.Sets[lines].CpuRead, "Echo (CPU) reads Swarm Points; nothing on the CPU reads Swarm Lines.");
        // #534: the Emission of GPU particles runs on the CPU, so its Point Set Count needs the points there; the events so far are counted on the GPU.
        Require(PointSetTable.Extract(CountedByCopy(graph, "vertex")).Sets[lines].CpuRead && PointSetTable.Extract(CountedByCopy(graph, "surface")).Sets[lines].CpuRead,
            "The Emission of Copy (GPU) counts Swarm Lines, so they are read back.");
        Require(!PointSetTable.Extract(CountedByCopy(graph, "events")).Sets[lines].CpuRead, "The events so far need no read-back.");

        // The GPU program publishes both: its particles and a publish-only chain.
        var package = SpawnableGroupPackage.Compile(graph);
        var json = JsonDocument.Parse(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms)).RootElement;
        var swarm = FindProgram(json, "pointSetPublishes") ?? throw new InvalidOperationException("No GPU program publishes Point Sets.");
        var publishes = swarm.GetProperty("pointSetPublishes").EnumerateArray().ToArray();
        var draws = swarm.GetProperty("topologyDraws").EnumerateArray().ToArray();
        Require(publishes.Length == 2 && publishes[0].GetProperty("set").GetInt32() == points && publishes[0].GetProperty("topology").GetInt32() == -1 &&
            publishes[0].GetProperty("points").GetInt32() == 64 && publishes[0].GetProperty("primitives").GetInt32() == 0,
            "Swarm publishes its 64 slots as Swarm Points: " + swarm.GetProperty("pointSetPublishes"));
        var chain = publishes[1];
        Require(chain.GetProperty("set").GetInt32() == lines && chain.GetProperty("points").GetInt32() == 64 &&
            chain.GetProperty("primitives").GetInt32() == 64 && draws.Length == 1 && draws[chain.GetProperty("topology").GetInt32()].GetProperty("publishOnly").GetBoolean() &&
            draws[0].GetProperty("rule").GetString() == "chain", "Swarm Lines come from a publish-only chain draw (never drawn).");
        Require(FindProgram(json, "pointSetPublishes", skip: 1) is null, "Copy only reads.");
        Require(TopologyLayer.ParticleRoute.Decode(graph.Nodes.First()) is null, "The sample has no Ribbon renderer: the topology is built only to publish.");

        // GPU sources reject the CPU-only rules.
        Expect(() => SpawnableGroupPackage.Compile(PointSetCompilationTests.Weighted(graph, "Position", "y", .1, .1)), "Point Set Weight runs on the CPU");

        // The native world reserves the regions after everything else and asks for Swarm Points only.
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                Check(Export<Advance>("libera_spawnable_host_advance")(host, 0, 1.0 / 60));
                var gpuData = Export<GpuData>("libera_spawnable_host_world_field_gpu_data");
                Check(gpuData(host, new byte[16], 0, null, 0, out var size));
                var words = new uint[size];
                Check(gpuData(host, new byte[16], 0, words, size, out _));
                var block = words[26];
                var tail = words[27];
                var pointsHeader = block + 1 + 26 * (uint)points;
                var linesHeader = block + 1 + 26 * (uint)lines;
                Require(tail > block && tail < size && (words[pointsHeader + 11] & 16) != 0 && (words[linesHeader + 11] & 17) == 17,
                    $"Both sets are GPU-published (lines for Swarm Lines) and word 27 ({tail}) starts the GPU-written regions.");
                var pointsRegion = block + words[pointsHeader + 2] - 8;
                var linesRegion = block + words[linesHeader + 2] - 8;
                Require(pointsRegion == tail && words[pointsRegion + 3] == 64 && words[linesRegion + 3] == 64 && words[linesRegion + 4] == 64 &&
                    words[linesRegion + 5] == 1 && size == linesRegion + GpuPointSetSources.RegionWords(64, 64),
                    "The regions sit at the end with their capacities and kinds.");
                Require(words[pointsHeader] == 0 && words[pointsHeader + 1] == 0, "Until the GPU writes it, a published set is empty.");

                var readBack = Export<ReadBack>("libera_spawnable_host_gpu_point_set_read_back");
                Check(readBack(host, new byte[16], 0, (uint)points, out var wantPoints));
                Check(readBack(host, new byte[16], 0, (uint)lines, out var wantLines));
                Require(wantPoints == 1 && wantLines == 0, "Only Swarm Points is read back (Echo reads it on the CPU).");

                // The reference region: Swarm's 16 live particles in 64 slots (the shader writes the same words).
                var particles = SwarmParticles();
                var reference = Export<ReferenceParticles>("libera_gpu_point_set_reference_particles");
                Check(reference(particles, 64, 64, 0, null, 0, out var regionWords));
                var region = new uint[regionWords];
                Check(reference(particles, 64, 64, 0, region, regionWords, out _));
                Require(region[0] == 16 && regionWords == (ulong)GpuPointSetSources.RegionWords(64, 0), "The reference keeps the 16 live particles.");
                var set = Export<SetGpu>("libera_spawnable_host_set_gpu_point_set");
                Check(set(host, new byte[16], 0, (uint)points, region, regionWords));
                Require(set(host, new byte[16], 0, (uint)points, region, regionWords - 1) == 1, "A region of the wrong size is rejected.");
                Require(set(host, new byte[16], 0, (uint)lines, region, regionWords) == 1, "A particle region is not a line set.");
                Check(Export<Advance>("libera_spawnable_host_advance")(host, 1.0 / 60, 1.0 / 60));

                // Install (GpuPointSetInstall) into the reader's words, then read point i through the C# twin of PointSet.lsl.
                Array.Copy(region, 0, words, pointsRegion, region.Length);
                words[pointsHeader] = region[0];
                words[pointsHeader + 1] = region[1];
                words[pointsHeader + 10] = region[2];
                var shader = new PointSetGpuTests.Reference(words);
                for (var index = 0; index < 16; index++)
                {
                    var location = shader.Sample((uint)points, 0, index, 0, 0);
                    var position = shader.Read(location, 0);
                    var uv1 = shader.Read(location, 4);
                    Require(Math.Abs(position[0] - (index * .25f - 2)) < 1e-6 && position[1] == 1 && uv1[0] == .1f && uv1[1] == .2f,
                        $"GPU readers see Swarm particle {index} as point {index}: {string.Join(", ", position)}.");
                }

                // The chain's reference: 16 points in one strip, 15 segments, total length 3.75.
                var topology = Export<ReferenceTopology>("libera_gpu_point_set_reference_topology");
                var (built, segments) = Chain();
                Check(topology(built, 16, 64, segments, 15, 64, 64, null, 0, out var lineWords));
                var lineRegion = new uint[lineWords];
                Check(topology(built, 16, 64, segments, 15, 64, 64, lineRegion, lineWords, out _));
                Require(lineRegion[0] == 16 && lineRegion[1] == 15 && Math.Abs(PointSetGpuTests.F(lineRegion[2]) - 3.75f) < 1e-5,
                    $"The chain publishes 16 points and 15 segments ({lineRegion[0]}, {lineRegion[1]}, {PointSetGpuTests.F(lineRegion[2])}).");
            }
            finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
        }
        finally { NativeLibrary.Free(library); }

        RunVelocity(graph, points);

        // The Particle Points card notes the readback (CPU readers) and its bytes; Topology Points only the GPU lag.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        workspace.EnterScopeGraph([workspace.CreateSnapshot().Nodes.Single(item => item.Kind.Value == GraphLayers.AttributeLayerKind).Id]);
        var text = LiberaFx.Services.Settings.LocalizationService.Shared;
        var particleCard = workspace.Nodes.Single(item => item.BaseDefinition.Kind.Value == PointSetTable.ParticlesKind);
        var topologyCard = workspace.Nodes.Single(item => item.BaseDefinition.Kind.Value == PointSetTable.TopologyKind);
        Require(particleCard.FieldReadbackSummary == text.Get("PointSet.Gpu.Readback", 2, 3, 4.5),
            "Particle Points of GPU Swarm note the readback (64 points = 4.5 KB): " + particleCard.FieldReadbackSummary);
        Require(topologyCard.FieldReadbackSummary == text.Get("PointSet.Gpu.Lag"), "Topology Points of GPU Swarm note the GPU lag: " + topologyCard.FieldReadbackSummary);
        Console.WriteLine("GPU Point Set sources: compile, package, reserved regions, readback hand-off, reference regions and card notes passed.");
        RunEvents();
    }

    // #347 Velocity: a reader of it makes the region one user column wider, and nothing else changes.
    private static void RunVelocity(GraphSnapshot graph, int points)
    {
        var plain = PointSetTable.Extract(graph).Sets[points];
        var read = PointSetCompilationTests.ReadVelocity(graph);
        var column = PointSetTable.Extract(read).Sets[points].VelocityColumn;
        Require(plain.VelocityColumn is null && column == 0, "Echo's Read Point Attribute of Velocity makes a column.");
        var package = SpawnableGroupPackage.Compile(read);
        var json = JsonDocument.Parse(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms)).RootElement;
        var publish = FindProgram(json, "pointSetPublishes")!.Value.GetProperty("pointSetPublishes").EnumerateArray()
            .Single(row => row.GetProperty("set").GetInt32() == points);
        Require(publish.GetProperty("values").EnumerateArray().Select(value => value.GetInt32()).SequenceEqual([1]) && !publish.TryGetProperty("events", out _),
            "Swarm publishes its Velocity (slot 1 of the layout): " + publish);
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            Check(Export<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
            try
            {
                Check(Export<Advance>("libera_spawnable_host_advance")(host, 0, 1.0 / 60));
                const uint stored = 1u << 17; // Core gpu_point_set::kLbPublishVelocity
                var reference = Export<ReferenceParticles>("libera_gpu_point_set_reference_particles");
                var particles = SwarmParticles();
                Check(reference(particles, 64, 64, stored, null, 0, out var count));
                var region = new uint[count];
                Check(reference(particles, 64, 64, stored, region, count, out _));
                Require(count == (ulong)GpuPointSetSources.RegionWords(64, 0, 1) && region[0] == 16 && region[5] == 3, "The region has one user column more.");
                var set = Export<SetGpu>("libera_spawnable_host_set_gpu_point_set");
                Check(set(host, new byte[16], 0, (uint)points, region, count));
                Check(reference(particles, 64, 64, 0, null, 0, out var plainCount));
                var without = new uint[plainCount];
                Check(reference(particles, 64, 64, 0, without, plainCount, out _));
                Require(set(host, new byte[16], 0, (uint)points, without, plainCount) == 1, "A region without the Velocity is rejected.");
            }
            finally { Check(Export<Release>("libera_spawnable_host_release")(host)); }
        }
        finally { NativeLibrary.Free(library); }
    }

    // #175 GPU Event Points: the program publishes them from its Events buffer and its packets record events.
    private static void RunEvents()
    {
        var graph = ParticleSamples.GpuEventPointSources();
        var table = PointSetTable.Extract(graph);
        var deaths = table.IndexOf(ParticleSamples.GpuEventDeaths);
        var emits = table.IndexOf(ParticleSamples.GpuEventEmits);
        var glitter = table.IndexOf(ParticleSamples.GpuEventGlitter);
        Require(deaths >= 0 && emits >= 0 && glitter >= 0 && table.Sets[deaths].Events == 1 && table.Sets[emits].Events == 2, "Event Points of GPU Sparks: deaths and Emit Event.");
        var package = SpawnableGroupPackage.Compile(graph);
        var json = JsonDocument.Parse(System.Text.Encoding.UTF8.GetString(package.RootGpuPrograms)).RootElement;
        var sparks = FindProgram(json, "pointSetPublishes") ?? throw new InvalidOperationException("Sparks publishes no Point Sets.");
        var publishes = sparks.GetProperty("pointSetPublishes").EnumerateArray().ToArray();
        Require(publishes.Length == 3 && publishes.All(row => row.GetProperty("topology").GetInt32() == -1 && row.GetProperty("points").GetInt32() == 64) &&
            publishes.Single(row => row.GetProperty("set").GetInt32() == deaths).GetProperty("events").GetInt32() == 1 &&
            publishes.Single(row => row.GetProperty("set").GetInt32() == emits).GetProperty("events").GetInt32() == 2 &&
            publishes.Single(row => row.GetProperty("set").GetInt32() == glitter).GetProperty("names").GetInt32() == 1 &&
            publishes.All(row => row.TryGetProperty("names", out _) == (row.GetProperty("set").GetInt32() == glitter)),
            "Sparks publishes its deaths (events 1), its Emit Events (events 2) and those named Glitter (names 1), 64 points each: " + sparks.GetProperty("pointSetPublishes"));
        foreach (var kernel in sparks.GetProperty("registerKernels").EnumerateArray())
        {
            var packet = Convert.FromBase64String(kernel.GetProperty("base64").GetString()!);
            Require(BitConverter.ToUInt32(packet, 56) == 1, "Both Sparks packets record events (header word 14).");
        }
        var copy = FindProgram(json, "registerKernels", skip: 1)!.Value;
        foreach (var kernel in copy.GetProperty("registerKernels").EnumerateArray())
            Require(BitConverter.ToUInt32(Convert.FromBase64String(kernel.GetProperty("base64").GetString()!), 56) == 0, "Copy records no events.");
        Require(sparks.GetProperty("registerKernels").EnumerateArray().Any(kernel =>
            Convert.FromBase64String(kernel.GetProperty("base64").GetString()!) is var bytes &&
            LiberaFx.Converter.Gpu.GpuPacketReader.Instructions(bytes).Any(instruction => (uint)instruction.Opcode == 69)), "The Update packet runs Emit Event (op 69).");

        // Core loads it (the packets and the publishes agree) and reserves the two regions.
        var bytesOut = SpawnableGroupPackageBinary.Serialize(package);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        Check(Export<Create>("libera_spawnable_host_create")(bytesOut, (ulong)bytesOut.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
        Check(Export<Release>("libera_spawnable_host_release")(host));

        // The packets as the engines read them: the second Emit Event carries the number of its name (#347).
        var containers = JsonSerializer.SerializeToUtf8Bytes(package.RootGpuContainers,
            new JsonSerializerOptions(JsonSerializerDefaults.Web) { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } });
        byte[] programs = package.RootGpuPrograms, render = package.RootRenderConfiguration, message = new byte[512];
        Require(Export<ReadPayload>("libera_gpu_payload_read")(containers, (ulong)containers.Length, programs, (ulong)programs.Length, render, (ulong)render.Length, 0,
            out var payload, message, (ulong)message.Length) == 0, "Core reads the programs: " + System.Text.Encoding.UTF8.GetString(message).TrimEnd('\0'));
        Export<DestroyPayload>("libera_gpu_payload_destroy")(payload);

        // #193: Pairs publishes the links its Constraint breaks, 8 a particle; its packets record no particle events.
        var links = table.IndexOf(ParticleSamples.GpuEventLinks);
        Require(links >= 0 && table.Sets[links].Events == PointSetTable.BrokenEvents && table.Sets[links].ParticleSystem == ParticleSamples.GpuEventPairs,
            "Event Points of GPU Pairs: broken links.");
        var pairs = FindProgram(json, "pointSetPublishes", skip: 1) ?? throw new InvalidOperationException("Pairs publishes no Point Sets.");
        var linkPublish = pairs.GetProperty("pointSetPublishes").EnumerateArray().Single();
        Require(linkPublish.GetProperty("set").GetInt32() == links && linkPublish.GetProperty("events").GetInt32() == 4 &&
            linkPublish.GetProperty("points").GetInt32() == 64 && linkPublish.GetProperty("primitives").GetInt32() == 0,
            "Pairs publishes its broken links (events 4), 8 x 8 points: " + linkPublish);
        foreach (var kernel in pairs.GetProperty("registerKernels").EnumerateArray())
            Require(BitConverter.ToUInt32(Convert.FromBase64String(kernel.GetProperty("base64").GetString()!), 56) == 0, "Pairs' packets record no events.");
        GraphSnapshot WithPairs(Func<GraphNodeSnapshot, GraphNodeSnapshot> change) => graph with
        {
            Nodes = graph.Nodes.Select(node => node.Name == ParticleSamples.GpuEventPairs ? change(node) : node).ToArray()
        };
        Expect(() => PointSetTable.Extract(WithPairs(node => ParticleConnect.Constraints(node).Aggregate(node, (left, card) => ParticleConnect.Remove(left, card.Id)))), "which has no Constraint");
        Expect(() => PointSetTable.Extract(WithPairs(node => ParticleSamples.WithGpuConstraints(ParticleConnect.WithCards(node, []), GpuConstraintSamples.CreateRope(), [[(GpuConstraintSamples.Links, 0)]], 0, 2))), "never break a link");

        // #347 event names: a name that nobody fires.
        var wrong = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Kind.Value != GraphLayers.AttributeLayerKind ? node : node with
            {
                ChildGraph = node.ChildGraph! with
                {
                    Nodes = node.ChildGraph.Nodes.Select(item => item.Name != ParticleSamples.GpuEventGlitter ? item : item with
                    {
                        Parameters = [.. item.Parameters!.Where(value => value.Id != EventNames.Parameter), new(EventNames.Parameter, "string", JsonSerializer.SerializeToElement("Gliter"))]
                    }).ToArray()
                }
            }).ToArray()
        };
        Expect(() => SpawnableGroupPackage.Compile(wrong), "reads the event 'Gliter', which no Emit Event of");

        // The running count of GPU events is not available on the CPU; this frame's points are.
        Expect(() => PointSetCountBinding.Bind(WithEventCount(graph, "events"), table), "running count (Events) is not available on the CPU");
        PointSetCountBinding.Bind(WithEventCount(graph, "points"), table);
        Console.WriteLine("GPU Event Points: compile, packet flag, broken links, Core load and the CPU-only count passed.");
    }

    // A Point Set Count of Spark deaths (domain "events" or "points") next to the systems.
    private static GraphSnapshot WithEventCount(GraphSnapshot graph, string domain)
    {
        var template = graph.Nodes[0];
        var count = template with
        {
            Id = Guid.NewGuid(), Name = "Count", Kind = new GraphNodeKind(PointSetCountBinding.Kind), ChildGraph = null,
            Parameters = [new NodeParameterSnapshot("pointSet", "string", JsonSerializer.SerializeToElement(ParticleSamples.GpuEventDeaths)),
                new NodeParameterSnapshot("domain", "string", JsonSerializer.SerializeToElement(domain))]
        };
        return graph with { Nodes = [.. graph.Nodes, count] };
    }

    public static void WriteFixture(string directory)
    {
        var graph = ParticleSamples.GpuPointSetSources();
        File.WriteAllBytes(Path.Combine(directory, "gpu-point-set-source.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)));
        File.WriteAllBytes(Path.Combine(directory, "particle-points.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(LiberaFx.Tests.RouteFixtures.ParticlePoints())));
        // "Swarm <id>", "Copy <id>", "Echo <id>": engines bind and find the systems by id.
        File.WriteAllLines(Path.Combine(directory, "gpu-point-set-source.nodes.txt"),
            graph.Nodes.Where(node => node.Name is ParticleSamples.GpuPointSetSwarm or ParticleSamples.GpuPointSetCopy or "Echo")
                .Select(node => $"{node.Name} {node.Id:D}"));
        // #175 GPU Event Points: "Sparks <id>", "Copy <id>", "Echo <id>"; #193 "Pairs", "Linkcopy", "Linkecho".
        var events = ParticleSamples.GpuEventPointSources();
        File.WriteAllBytes(Path.Combine(directory, "gpu-event-points.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(events)));
        File.WriteAllLines(Path.Combine(directory, "gpu-event-points.nodes.txt"),
            events.Nodes.Where(node => node.Name is ParticleSamples.GpuEventSparks or ParticleSamples.GpuPointSetCopy or "Echo"
                    or ParticleSamples.GpuEventPairs or ParticleSamples.GpuEventLinkCopy or ParticleSamples.GpuEventLinkEcho)
                .Select(node => $"{node.Name.Replace(" ", "")} {node.Id:D}"));
        // #212 indirect GPU spawn: GpuEventRockets, "Rockets <id>", "Sparks <id>".
        var fireworks = ParticleSamples.GpuEventRockets();
        File.WriteAllBytes(Path.Combine(directory, "gpu-fireworks.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(fireworks)));
        File.WriteAllLines(Path.Combine(directory, "gpu-fireworks.nodes.txt"),
            fireworks.Nodes.Where(node => node.Name is ParticleSamples.GpuFireworksRockets or ParticleSamples.GpuFireworksSparks)
                .Select(node => $"{node.Name} {node.Id:D}"));
        GpuEventSpawnGroupTests.WriteFixture(directory);
        // #399 spray of a Fluid 3D's water: "Drops <id>".
        FluidSprayTests.WriteFixture(directory);
        // #175 GPU Collide Hit → Emit Event: CollideFixtures.GpuSplash, "Drops <id>", "Splash <id>".
        var splash = CollideFixtures.GpuSplash();
        File.WriteAllBytes(Path.Combine(directory, "gpu-collide-splash.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(splash)));
        File.WriteAllLines(Path.Combine(directory, "gpu-collide-splash.nodes.txt"),
            splash.Nodes.Where(node => node.Name is "Drops" or "Splash").Select(node => $"{node.Name} {node.Id:D}"));
        // #175 GPU Decal Renderer: GpuDecalRowFixture, "Decals <id>" (engine checks read the rows back).
        var decals = GpuDecalRowFixture.Create();
        File.WriteAllBytes(Path.Combine(directory, "gpu-decal.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(decals)));
        File.WriteAllLines(Path.Combine(directory, "gpu-decal.nodes.txt"),
            decals.Nodes.Where(node => node.Kind.Value == "GpuParticle").Select(node => $"Decals {node.Id:D}"));
    }

    // 64 slots, every fourth alive: Swarm's particle i (slot 4i) at (0.25 i - 2, 1, 0), still, size (0.1, 0.2).
    private static byte[] SwarmParticles()
    {
        var bytes = new byte[64 * GpuParticleLayout.Stride];
        for (var index = 0; index < 16; index++)
        {
            var at = index * 4 * GpuParticleLayout.Stride;
            void Write(int offset, params float[] values) => Buffer.BlockCopy(values, 0, bytes, at + offset, values.Length * 4);
            Write(GpuParticleLayout.PositionOffset, index * .25f - 2, 1, 0);
            Write(GpuParticleLayout.AgeOffset, .5f);
            Write(GpuParticleLayout.LifetimeOffset, 1000);
            Write(GpuParticleLayout.ColorOffset, .2f, .4f, .6f, 1);
            Write(GpuParticleLayout.SizeOffset, .1f, .2f);
            BitConverter.TryWriteBytes(bytes.AsSpan(at + GpuParticleLayout.SeedOffset), (uint)(index * 7919));
            BitConverter.TryWriteBytes(bytes.AsSpan(at + GpuParticleLayout.AliveOffset), 1u);
        }
        return bytes;
    }

    // GpuTopology's chain of the 16 particles: one strip (first 0, last 15), segments start at 0..14.
    private static (float[] Points, uint[] Segments) Chain()
    {
        var points = new float[64 * 12];
        for (var index = 0; index < 16; index++)
        {
            float[] point = [index * .25f - 2, 1, 0, .05f, .2f, .4f, .6f, 1, 0, 0, BitConverter.UInt32BitsToSingle(0), BitConverter.UInt32BitsToSingle(15)];
            Array.Copy(point, 0, points, index * 12, 12);
        }
        return (points, Enumerable.Range(0, 15).Select(index => (uint)index).ToArray());
    }

    private static JsonElement? FindProgram(JsonElement element, string property, int skip = 0)
    {
        var found = new List<JsonElement>();
        void Walk(JsonElement item)
        {
            if (item.ValueKind == JsonValueKind.Object)
            {
                if (item.TryGetProperty(property, out _)) found.Add(item);
                foreach (var child in item.EnumerateObject()) Walk(child.Value);
            }
            else if (item.ValueKind == JsonValueKind.Array)
                foreach (var child in item.EnumerateArray()) Walk(child);
        }
        Walk(element);
        return found.Count > skip ? found[skip] : null;
    }

    private static void Check(int result)
    {
        if (result != 0) throw new InvalidOperationException("Native call failed: " + result);
    }

    private static void Expect(Action action, string message)
    {
        try { action(); }
        catch (Exception error) when (error.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException("Expected an error containing: " + message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadPayload(byte[]? containers, ulong containerBytes, byte[] programs, ulong programBytes,
        byte[] render, ulong renderBytes, uint featureLevel, out nint payload, byte[] message, ulong messageCapacity);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void DestroyPayload(nint payload);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GpuData(ulong host, byte[] container, ulong instanceId, uint[]? output, uint capacity, out uint words);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReadBack(ulong host, byte[] container, ulong instanceId, uint set, out uint wanted);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetGpu(ulong host, byte[] container, ulong instanceId, uint set, uint[] words, ulong count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReferenceParticles(byte[] particles, uint slots, uint points, uint events, uint[]? output, ulong capacity, out ulong words);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ReferenceTopology(float[] points, uint built, uint pointCapacity, uint[] segments, uint segmentCount,
        uint pointLimit, uint primitiveLimit, uint[]? output, ulong capacity, out ulong words);
}
