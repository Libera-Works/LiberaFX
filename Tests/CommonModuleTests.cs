using System.Numerics;
using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;

// #170 standard modules: every module loads as a locked standard group with valid metadata; placed with instance
// values (no wired constants) they run on the native runtime: Initialize Particle sets the size range, Add Velocity
// keeps directions inside its cone, Kill in Sphere removes the particles outside, and a run repeats exactly. The
// Stretch by Speed and Camera Offset compile in a sprite Render Graph; Spawn per Unit Distance in Emission.
internal static class CommonModuleTests
{
    public static void Run()
    {
        VerifyCatalog();
        VerifyRuntime();
        VerifyRenderAndEmission();
        VerifyRenderModules();
    }

    private static void VerifyCatalog()
    {
        var root = Path.Combine(Path.GetTempPath(), "liberafx-common-modules-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        try
        {
            var modulesDirectory = Path.Combine(AppContext.BaseDirectory, "Assets", "Modules");
            using var catalog = new GroupAssetCatalog(new TeamProfilesService(Path.Combine(root, "profiles.json")), modulesDirectory);
            Require(catalog.Warnings.Length == 0, "The standard module catalog loads without warnings: " + string.Join("; ", catalog.Warnings));
            foreach (var id in CpuParticleModuleLibrary.CommonModuleIds)
            {
                var asset = catalog.Assets.SingleOrDefault(item => item.Id == id);
                Require(asset is { Origin: GroupAssetOrigin.Standard, Locked: true, Revision: 1 }, $"Module {id} is a locked standard group.");
                Require(asset!.Graph.ExposedItems is { Count: > 0 } || id == CpuParticleModuleLibrary.FlatOnGroundId, $"{asset.Name} exposes its settings.");
                Require(!asset.Graph.Nodes.Any(node => node.Kind.Value == "LifeTime"), $"{asset.Name} adds no Life Time.");
            }
            Console.WriteLine($"  {CpuParticleModuleLibrary.CommonModuleIds.Count} #170 modules load as locked standard groups");
        }
        finally { Directory.Delete(root, true); }
    }

    private static void VerifyRuntime()
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var memory = Marshal.AllocHGlobal(CpuParticleSnapshotLayout.Size);
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var create = Export<CreateHost>("libera_spawnable_host_create");
            var release = Export<Release>("libera_spawnable_host_release");
            var advance = Export<Advance>("libera_spawnable_host_advance");
            var count = Export<Count>("libera_spawnable_host_cpu_particle_count");
            var particle = Export<Particle>("libera_spawnable_host_cpu_particle_at");

            var setProperty = Export<SetProperty>("libera_spawnable_host_set_game_property");

            List<Dictionary<ulong, (Vector3 Position, Vector2 Size)>> Play(GraphSnapshot graph, int last, Func<int, double>? progress = null)
            {
                GraphValidator.ValidateDocument(graph);
                var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
                Check(create(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host));
                try
                {
                    var key = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind)).Id.ToByteArray(true);
                    var frames = new List<Dictionary<ulong, (Vector3, Vector2)>>();
                    for (var frame = 0; frame <= last; ++frame)
                    {
                        if (progress is not null) Check(setProperty(host, "progress", [progress(frame)], 1));
                        Check(advance(host, frame / 60.0, frame == 0 ? 0 : 1 / 60.0));
                        Check(count(host, key, out var alive));
                        var particles = new Dictionary<ulong, (Vector3, Vector2)>();
                        for (var index = 0u; index < alive; ++index)
                        {
                            Check(particle(host, key, index, memory));
                            float Lane(int lane) => (float)CpuParticleSnapshotLayout.Lane(memory, lane);
                            particles[(ulong)Marshal.ReadInt64(memory)] = (new(Lane(0), Lane(1), Lane(2)), new(Lane(7), Lane(8)));
                        }
                        frames.Add(particles);
                    }
                    return frames;
                }
                finally { Check(release(host)); }
            }

            GraphSnapshot Effect(bool kill) => EditStages(
                spawn: (input, output, nodes, edges) =>
                {
                    var init = StandardModuleInstance.Create(CpuParticleModuleLibrary.InitializeParticleId, Guid.NewGuid(), null, 300, 0,
                        ("Life Min", 2d), ("Life Max", 2d), ("Size", new double[] { .1, .1 }), ("Size Random", .5));
                    var velocity = StandardModuleInstance.Create(CpuParticleModuleLibrary.AddVelocityId, Guid.NewGuid(), null, 300, 300,
                        ("Direction", new double[] { 1, 0, 0 }), ("Cone Angle (deg)", 20d), ("Speed Min", 3d), ("Speed Max", 3d));
                    nodes.Add(init.Node);
                    nodes.Add(velocity.Node);
                    edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId is "life" or "size" or "velocity");
                    edges.Add(new(init.Node.Id, output.Id, "life", init.Out("Life")));
                    edges.Add(new(init.Node.Id, output.Id, "size", init.Out("Size")));
                    edges.Add(new(velocity.Node.Id, output.Id, "velocity", velocity.Out("Velocity")));
                },
                update: (input, output, nodes, edges) =>
                {
                    if (!kill) return;
                    var sphere = StandardModuleInstance.Create(CpuParticleModuleLibrary.KillInSphereId, Guid.NewGuid(), null, 300, 300,
                        ("Radius", 1d), ("Invert", 1d));
                    nodes.Add(sphere.Node);
                    edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "life");
                    edges.Add(new(input.Id, sphere.Node.Id, sphere.In("Position"), "position"));
                    edges.Add(new(input.Id, sphere.Node.Id, sphere.In("Life"), "life"));
                    edges.Add(new(sphere.Node.Id, output.Id, "life", sphere.Out("Life")));
                });

            // #138 One by One: at second 1, the particle's ID is the number, the size is the Amount.
            void VerifyOneByOne(double delay, double duration)
            {
                const double Time = 1;
                var alive = Play(EditStages(spawn: (_, _, _, _) => { }, update: (_, output, nodes, edges) =>
                {
                    GraphNodeSnapshot Add(string kind, params NodeParameterSnapshot[] values)
                    {
                        var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
                        nodes.Add(new(Guid.NewGuid(), definition.Kind, kind, 0, 600, definition.PortType, definition.PortCategory, Parameters: values));
                        return nodes[^1];
                    }
                    var module = StandardModuleInstance.Create(CpuParticleModuleLibrary.OneByOneId, Guid.NewGuid(), null, 300, 600, ("Delay", delay), ("Duration", duration));
                    nodes.Add(module.Node);
                    var (clock, number, size) = (Add("Float", new NodeParameterSnapshot("value", "float", System.Text.Json.JsonSerializer.SerializeToElement(Time))),
                        Add("CpuParticleId"), Add("ScalarToVector2"));
                    edges.RemoveAll(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "size");
                    edges.Add(new(clock.Id, module.Node.Id, module.In("Time")));
                    edges.Add(new(number.Id, module.Node.Id, module.In("Number"), "value"));
                    edges.Add(new(module.Node.Id, size.Id, "a", module.Out("Amount")));
                    edges.Add(new(size.Id, output.Id, "size"));
                }), 40)[^2]; // every particle of the last frame but one was updated at least once in the last frame
                var amounts = alive.OrderBy(item => item.Key).Select(item => (Number: item.Key, Amount: (double)item.Value.Size.X)).ToArray();
                foreach (var (number, amount) in amounts.SkipLast(10)) // the newest were only spawned
                {
                    var wanted = Math.Clamp((Time - number * delay) / Math.Max(duration, .001), 0, 1);
                    Require(Math.Abs(amount - wanted) < 1e-4, $"One by One gives number {number} the Amount {wanted:F4}, not {amount:F4} (Duration {duration}).");
                }
                Require(amounts.First().Amount == 1 && amounts.SkipLast(10).Last().Amount == 0 && (duration == 0 || amounts.Any(item => item.Amount is > .1 and < .9)),
                    "The check of One by One sees numbers before, during and after their turn.");
            }

            // #138: with a number from the game in place of the time, the lights go back when the number falls: at the same number
            // they stand at the same places, bit for bit, whichever side it came from.
            void VerifyProgress()
            {
                const int Hold = 4, Steps = 14; // the number stays for four frames: 0, .4 … 2.8 … .4, 0
                var frames = Play(DrivenByProgress(ParticleSamples.Create(ParticleSamples.OneByOneName)), Hold * (Steps + 1), frame => Math.Min(frame / Hold, Math.Max(0, Steps - frame / Hold)) * .4);
                Dictionary<ulong, (Vector3 Position, Vector2 Size)> At(int step) => frames[step * Hold + Hold - 1];
                for (var step = 1; step < Steps / 2; step++)
                {
                    var (up, down) = (At(step), At(Steps - step));
                    Require(up.Count == 24 && up.All(item => down[item.Key].Position == item.Value.Position), $"Progress {step * .4:F1} shows the same places on the way back.");
                }
                Require(At(1).Any(item => item.Value.Position != At(Steps / 2)[item.Key].Position), "Progress moves the lights.");
            }

            // #138 CpuTextReveal: Progress 0 to 1 in 1.2 s, the word stands; 1 to 2 from 2.2 s to 7.4 s, the letters drift away, the last one
            // first; back from 7.5 s to 10.5 s; the word lies down from 11.3 s to 12.5 s. The same Progress shows the same places on both ways.
            void VerifyReveal()
            {
                var graph = ParticleSamples.Create(ParticleSamples.TextRevealName);
                static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) => graph.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);
                int Noises(string stage) => All(All(graph).Single(node => CpuParticleSchema.Name(node.Kind) == stage).ChildGraph!).Count(node => GraphNodeDefinition.Find(node.Kind)?.TypeName == "CurlNoise");
                Require(Noises("CpuParticleSpawn") == 3 && Noises("CpuParticleUpdate") == 0, "The flow is asked once, at birth, and not in Update.");
                var frames = Play(graph, 750);
                float Apart(int one, int other) => frames[one].Max(item => Vector3.Distance(item.Value.Position, frames[other][item.Key].Position));
                var word = frames[75];
                var middle = (word.Values.Max(item => item.Position.X) + word.Values.Min(item => item.Position.X)) / 2;
                Require(word.Count > 1500 && Apart(75, 130) < 1e-4f && Apart(75, 660) < 1e-4f && Apart(30, 75) > .1f, $"The word stands after 1.2 s, and again after the drift ({word.Count} points).");
                int Gone(int frame, bool right) => word.Count(item => item.Value.Position.X > middle == right && Vector3.Distance(item.Value.Position, frames[frame][item.Key].Position) > .02f);
                Require(Gone(200, true) > 100 && Gone(200, false) == 0, $"The last letter drifts away first ({Gone(200, true)} points right of the middle, {Gone(200, false)} left).");
                Require(frames[446].Values.All(item => item.Size.X < .03f), "Every point is small, and dark, at Progress 2.");
                foreach (var (there, back) in new[] { (12, 738), (36, 714), (184, 600), (236, 570), (288, 540), (340, 510), (392, 480) })
                    Require(Apart(there, back) < 5e-3f, $"CpuTextReveal, frame {there}: {Apart(there, back):F4} m from the same Progress on the way back.");
            }

            var free = Play(Effect(false), 40);
            // Initialize Particle: Size .1 × (1 ± .5), not all the same.
            var sizes = free[^1].Values.Select(item => item.Size.X).ToArray();
            Require(sizes.Length > 20 && sizes.All(size => size >= .05f - 1e-5f && size <= .15f + 1e-5f) && sizes.Max() - sizes.Min() > .05f,
                $"Initialize Particle gives sizes in .05-.15 ({sizes.Min():F3}-{sizes.Max():F3}).");
            // Add Velocity: the first step of a newborn particle leaves along +X inside the 20° cone (gravity bends
            // it by about 3 degrees in one step; one that is born early in its step (#624) has nearly two behind it).
            var angles = Enumerable.Range(1, free.Count - 2).SelectMany(frame => free[frame]
                .Where(item => !free[frame - 1].ContainsKey(item.Key) && free[frame + 1].ContainsKey(item.Key))
                .Select(item =>
                {
                    var step = Vector3.Normalize(free[frame + 1][item.Key].Position - item.Value.Position);
                    return MathF.Acos(Math.Clamp(step.X, -1, 1)) * 180 / MathF.PI;
                })).ToArray();
            Require(angles.Length > 20 && angles.Max() < 27 && angles.Max() > 10,
                $"Add Velocity keeps directions in its 20° cone around +X (max {angles.Max():F1}°).");
            // Kill in Sphere (Invert): nothing alive outside 1 m (plus one step of travel: Update reads the step-start position); fewer than without it.
            var killed = Play(Effect(true), 40);
            var farthest = killed.SelectMany(frame => frame.Values).Max(item => item.Position.Length());
            Require(farthest < 1.15f && killed[^1].Count < free[^1].Count,
                $"Kill in Sphere removes particles outside 1 m (farthest {farthest:F3} m; {killed[^1].Count} < {free[^1].Count}).");
            var again = Play(Effect(true), 40);
            Require(again[^1].Count == killed[^1].Count && again[^1].All(item => killed[^1].TryGetValue(item.Key, out var other) && other == item.Value),
                "Modules are deterministic: the same effect plays the same particles.");
            VerifyOneByOne(.02, .5);
            VerifyOneByOne(.02, 0); // jumps from 0 to 1
            VerifyProgress();
            VerifyReveal();
            Console.WriteLine($"  Initialize Particle sizes {sizes.Min():F3}-{sizes.Max():F3}, cone max {angles.Max():F1}°, kill radius {farthest:F3} m");
        }
        finally
        {
            Marshal.FreeHGlobal(memory);
            NativeLibrary.Free(library);
        }
    }

    // An Input Property in the place of the Time node of Update.
    private static GraphSnapshot DrivenByProgress(GraphSnapshot graph)
    {
        GraphNodeDefinition Definition(string kind) => GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
        var pin = Guid.Empty;
        GraphNodeSnapshot Replace(GraphNodeSnapshot node)
        {
            if (node.Kind.Value != "Time") return node.ChildGraph is { } child ? node with { ChildGraph = child with { Nodes = [.. child.Nodes.Select(Replace)] } } : node;
            pin = node.Id;
            var input = Definition("CpuParticleInputFloat");
            return new(node.Id, input.Kind, "Progress", node.X, node.Y, input.PortType, input.PortCategory);
        }
        var nodes = graph.Nodes.Select(Replace).ToList();
        Require(pin != Guid.Empty, "The sample reads the time.");
        var property = GraphNodeDefinition.Find(GraphNodeKind.InputProperty)!;
        nodes.Add(new(Guid.NewGuid(), property.Kind, "Progress", 0, 0, property.PortType, property.PortCategory,
            Parameters: [new("name", "string", System.Text.Json.JsonSerializer.SerializeToElement("progress"))]));
        var system = nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        return graph with { Nodes = nodes, Connections = [.. graph.Connections, new(nodes[^1].Id, system.Id, CpuParticleSchema.PortId(pin), "value")] };
    }

    // #346, #347: Fade by Distance and Twinkle in a sprite Render Graph, calculated by Core, and the GPU takes them.
    private static void VerifyRenderModules()
    {
        var library = System.Runtime.InteropServices.NativeLibrary.Load(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => System.Runtime.InteropServices.Marshal.GetDelegateForFunctionPointer<T>(System.Runtime.InteropServices.NativeLibrary.GetExport(library, name));
            GraphNodeSnapshot Card(string kind, StandardModuleInstance module)
            {
                var definition = GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == kind);
                var graph = RenderGraphSchema.CreateDefault(definition.Kind);
                var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
                var edges = graph.Connections.ToList();
                foreach (var (pin, port) in new[] { ("Position", "position"), ("Color", "color"), ("Size", "size") })
                {
                    if (module.Node.ChildGraph!.Nodes.All(node => !GroupBoundarySchema.IsInput(node.Kind) || node.Name != pin)) continue;
                    var edge = edges.Single(item => item.TargetNodeId == output.Id && item.TargetPortId == port);
                    edges.Add(edge with { TargetNodeId = module.Node.Id, TargetPortId = module.In(pin) });
                    if (pin == "Position") continue;
                    edges.Remove(edge);
                    edges.Add(new(module.Node.Id, output.Id, port, module.Out(pin)));
                }
                return new(Guid.NewGuid(), definition.Kind, kind, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: GroupExposedItems.Materialize(new([.. graph.Nodes, module.Node], edges)));
            }
            StandardModuleInstance Made(Guid id, params (string, object)[] settings) => StandardModuleInstance.Create(id, Guid.NewGuid(), null, 0, 0, settings);
            (double Alpha, double Width) At(StandardModuleInstance module, double x, double age, double seed)
            {
                var compiled = RenderGraphCompilation.Compile(Card("CpuParticleSpriteDraw", module));
                Require(Export<ValueLogicTests.GraphCreate>("libera_render_graph_create")(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, module.Asset.Name + " must load.");
                try
                {
                    var (output, particle) = (new double[compiled.Stride], new byte[160]);
                    foreach (var (offset, value) in new[] { (0, x), (48, 1d), (56, 1), (64, 1), (72, .5), (80, 2), (88, 2), (96, age), (104, 10) }) BitConverter.TryWriteBytes(particle.AsSpan(offset), value);
                    BitConverter.TryWriteBytes(particle.AsSpan(112), (ulong)seed);
                    Require(Export<ValueLogicTests.GraphEvaluate>("libera_render_graph_evaluate")(graph, particle, 1, IntPtr.Zero, 0, output) == 0, module.Asset.Name + " must run.");
                    return (output[compiled.Outputs.Single(item => item.Id == "color").Offset + 3], output[compiled.Outputs.Single(item => item.Id == "size").Offset]);
                }
                finally { Export<ValueLogicTests.GraphDestroy>("libera_render_graph_destroy")(graph); }
            }
            static bool Near(double a, double b) => Math.Abs(a - b) < 1e-5;
            foreach (var (full, gone, x, wanted) in new[] { (1d, 3d, 1.5, 1d), (1, 3, 3, .5), (1, 3, 5, 0), (3, 1, 1.5, 0), (3, 1, 3, .5), (3, 1, 5, 1), (2, 2, 9, 1) })
            {
                // Point at x = 1, so the distance is x - 1.
                var got = At(Made(CpuParticleModuleLibrary.FadeByDistanceId, ("Point", new[] { 1d, 0, 0 }), ("Full At", full), ("Gone At", gone)), x, 0, 1);
                Require(Near(got.Alpha, .5 * wanted) && Near(got.Width, 2 * wanted), $"Fade by Distance from {full} to {gone}, {x - 1} away: {got}, not {wanted} of it.");
            }
            foreach (var age in new[] { 0, .1, .125, .25, 1.05 })
                Require(Near(At(Made(CpuParticleModuleLibrary.TwinkleId, ("Variation", 0d), ("Strength", .6)), 0, age, 7).Alpha, .5 * (1 - .6 * (1 - Math.Cos(age * 4 * Math.Tau)) / 2)), $"All twinkle together without Variation, at {age} s.");
            var varied = Made(CpuParticleModuleLibrary.TwinkleId);
            var own = Enumerable.Range(0, 100).Select(step => At(varied, 0, step / 100d, 7).Alpha).ToArray();
            Require(own.Min() < .5 * .25 && own.Max() > .5 * .95 && own.All(alpha => alpha > .5 * .2 - 1e-5 && alpha < .5 + 1e-5), $"Twinkle goes from 1 - Strength to 1: {own.Min()} to {own.Max()}.");
            foreach (var id in new[] { CpuParticleModuleLibrary.FadeByDistanceId, CpuParticleModuleLibrary.TwinkleId })
                LiberaFx.Services.Gpu.GpuRenderGraph.Compile(Card("GpuParticleSpriteRenderer", Made(id)), new LiberaFx.Services.Gpu.GpuEditorState());
        }
        finally { System.Runtime.InteropServices.NativeLibrary.Free(library); }
        Console.WriteLine("  Fade by Distance and Twinkle give their values in a Render Graph, and the GPU takes them");
    }

    // Stretch by Speed and Camera Offset in a sprite Render Graph, Spawn per Unit Distance in Emission: all compile.
    private static void VerifyRenderAndEmission()
    {
        var graph = ParticleSamples.Create("CpuFountain");
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var child = system.ChildGraph!;
        var draw = child.Nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpriteDraw");
        var render = ParticleSamples.AlongVelocity(draw.Kind, .05);
        var output = render.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var offset = StandardModuleInstance.Create(CpuParticleModuleLibrary.CameraOffsetId, Guid.NewGuid(), null, 0, 400, ("Offset", .3));
        var positionEdge = render.Connections.Single(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "position");
        render = render with
        {
            Nodes = [.. render.Nodes, offset.Node],
            Connections = [.. render.Connections.Where(edge => edge != positionEdge),
                new(positionEdge.SourceNodeId, offset.Node.Id, offset.In("Position"), positionEdge.SourcePortId),
                new(offset.Node.Id, output.Id, "position", offset.Out("Position"))]
        };
        var existing = ParticleEmission.Stage(child);
        var emission = existing ?? ParticleEmission.Create(Guid.NewGuid(), 30, 0);
        var perDistance = StandardModuleInstance.Create(CpuParticleModuleLibrary.SpawnPerUnitDistanceId, Guid.NewGuid(), null, 520, 600, ("Per Metre", 20d));
        var requests = emission.ChildGraph!.Nodes.Single(node => GroupBoundarySchema.IsOutput(node.Kind));
        var requestEdge = emission.ChildGraph.Connections.Single(edge => edge.TargetNodeId == requests.Id);
        var sum = new GraphNodeSnapshot(Guid.NewGuid(), GraphNodeDefinition.Find(new("Add"))!.Kind, "Add", 1300, 400, "Float", GraphPortCategory.Parameter);
        var newEmission = emission with
        {
            ChildGraph = emission.ChildGraph with
            {
                Nodes = [.. emission.ChildGraph.Nodes, perDistance.Node, sum],
                Connections = [.. emission.ChildGraph.Connections.Where(edge => edge != requestEdge),
                    new(requestEdge.SourceNodeId, sum.Id, "a", requestEdge.SourcePortId),
                    new(perDistance.Node.Id, sum.Id, "b", perDistance.Out("Emitted Total")),
                    new(sum.Id, requests.Id, requestEdge.TargetPortId, null)]
            }
        };
        var edited = graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != system.Id ? node : system with
            {
                ChildGraph = child with
                {
                    Nodes = [.. child.Nodes.Select(item => item.Id == draw.Id ? item with { ChildGraph = render } :
                        item.Id == emission.Id ? newEmission : item), .. existing is null ? [newEmission] : Array.Empty<GraphNodeSnapshot>()]
                }
            }).ToArray()
        };
        GraphValidator.ValidateDocument(edited);
        var package = SpawnableGroupPackage.Compile(edited);
        Require(SpawnableGroupPackageBinary.Serialize(package).Length > 0, "Stretch by Speed, Camera Offset and Spawn per Unit Distance compile.");
        Console.WriteLine("  Stretch by Speed + Camera Offset (Render Graph) and Spawn per Unit Distance (Emission) compile");
    }

    // The CpuFountain sample with its Spawn and Update graphs edited.
    private static GraphSnapshot EditStages(
        Action<GraphNodeSnapshot, GraphNodeSnapshot, List<GraphNodeSnapshot>, List<GraphConnectionSnapshot>> spawn,
        Action<GraphNodeSnapshot, GraphNodeSnapshot, List<GraphNodeSnapshot>, List<GraphConnectionSnapshot>> update)
    {
        var graph = ParticleSamples.Create("CpuFountain");
        var system = graph.Nodes.Single(node => CpuParticleSchema.IsContainer(node.Kind));
        var child = system.ChildGraph!;
        GraphNodeSnapshot Edit(GraphNodeSnapshot stage,
            Action<GraphNodeSnapshot, GraphNodeSnapshot, List<GraphNodeSnapshot>, List<GraphConnectionSnapshot>> edit)
        {
            var nodes = stage.ChildGraph!.Nodes.ToList();
            var edges = stage.ChildGraph.Connections.ToList();
            var input = nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesInput");
            if (input is null)
            {
                var definition = GraphNodeDefinition.All.Single(item => item.TypeName == "CpuParticleAttributesInput");
                input = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Particle attributes", 0, 400, definition.PortType, definition.PortCategory);
                nodes.Add(input);
            }
            var output = nodes.Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleAttributesOutput");
            edit(input, output, nodes, edges);
            return stage with { ChildGraph = stage.ChildGraph with { Nodes = [.. nodes], Connections = [.. edges] } };
        }
        return graph with
        {
            Nodes = graph.Nodes.Select(node => node.Id != system.Id ? node : system with
            {
                ChildGraph = child with
                {
                    Nodes = child.Nodes.Select(item => CpuParticleSchema.Name(item.Kind) switch
                    {
                        "CpuParticleSpawn" => Edit(item, spawn),
                        "CpuParticleUpdate" => Edit(item, update),
                        _ => item
                    }).ToArray()
                }
            }).ToArray()
        };
    }

    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
    private static void Check(int result) => Require(result == 0, "Native operation failed: " + result);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int CreateHost(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Advance(ulong host, double time, double delta);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SetProperty(ulong host, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, double[] values, uint width);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Count(ulong host, byte[] id, out uint count);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Particle(ulong host, byte[] id, uint index, nint output);
}
