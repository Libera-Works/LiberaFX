using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;

internal static class ParticleSamplesTests
{
    /// <summary>--particle-sample-fixtures: every sample as a package, for the native and engine tests.</summary>
    public static void WriteFixtures(string output)
    {
        Directory.CreateDirectory(output);
        foreach (var name in BundledSamples.Names)
        {
            Console.WriteLine("Writing particle sample: " + name);
            File.WriteAllBytes(Path.Combine(output, name + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(BundledSamples.Open(name))));
        }
        // The engine checks of the amount of water: tanks that rock, without a source.
        foreach (var volume in new[] { false, true })
            File.WriteAllBytes(Path.Combine(output, (volume ? "RockingTank" : "RockingWater") + ".lfxp"),
                SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(TestGraphs.RockingWater(volume))));
        // The batch tests of the three engines: a burst that draws into the picture, so it may be one draw with another (draw::mayShareBatch).
        File.WriteAllBytes(Path.Combine(output, "ShockwaveInPicture.lfxp"),
            SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(IntoPicture(BundledSamples.Open("DistortionShockwave")))));
        // The figure of the animation samples, with the table of what happens when.
        File.Copy(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", "Humanoid.glb"), Path.Combine(output, "Humanoid.glb"), true);
        // Libera.Runtime.SceneColour: the smoke that looks the same at every exposure.
        File.WriteAllBytes(Path.Combine(output, "Fluid3DSmokeCompensated.lfxp"), SpawnableGroupPackageBinary.Serialize(
            SpawnableGroupPackage.Compile(WithExposureCompensation(BundledSamples.Open("Fluid3DSmoke"), 1))));
        // The engine checks of the pushing Fields compare the smoke of the frozen FluidWind with the same smoke without a wind: no force moves it to a side.
        var windy = TestGraphs.Place(LiberaFx.Services.Assets.EffectNodeAssets.Load(Path.Combine(AppContext.BaseDirectory, "PastAssets", "FluidWind", "FluidWind.lfxproj")).Root, "FluidWind");
        File.WriteAllBytes(Path.Combine(output, "FluidWind.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(windy)));
        File.WriteAllBytes(Path.Combine(output, "StillSmoke.lfxp"), SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Unpushed(windy))));
    }

    // Every renderer draws into the framebuffer (the empty name) instead of its render target slot.
    private static GraphSnapshot IntoPicture(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node with
        {
            ChildGraph = node.ChildGraph is { } child ? IntoPicture(child) : null,
            Parameters = node.Parameters is null ? null : [.. node.Parameters.Select(parameter => parameter.Id == RenderTargets.ParameterId
                ? parameter with { Value = JsonSerializer.SerializeToElement("") } : parameter)]
        })]
    };

    // #472: a card that is only moved, on any level, leaves the exported file as it was.
    private static GraphSnapshot Moved(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node with
        {
            X = node.X + 137,
            Y = node.Y + 91,
            ChildGraph = node.ChildGraph is { } child ? Moved(child) : null
        })]
    };

    // #503: without an Engine Material, which no bundled sample can bring, a decal is a flat square in every engine.
    // The squares of GpuDecalLights are meant: a floor of lights.
    private static void RequireNoBareDecal(string name, GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
        {
            if (DecalRenderer.Is(node.Kind)) throw new InvalidOperationException($"{name}: the decal '{node.Name}' shows as a square.");
            if (node.ChildGraph is { } child) RequireNoBareDecal(name, child);
        }
    }

    // #503: what does not end by itself stands where its owner stands, and goes with it.
    private static void RequireAtOwner(string name, GraphSnapshot graph)
    {
        graph = RerouteLowering.Lower(graph);   // the matrix may come by name
        bool FromOwner(Guid id) => graph.Nodes.Any(node => node.Id == id && OwnerMatrixLowering.IsNode(node.Kind)) ||
            graph.Connections.Any(edge => edge.TargetNodeId == id && FromOwner(edge.SourceNodeId));
        foreach (var draw in graph.Nodes.Where(node => DirectDrawSchema.IsNode(node.Kind)))
            if (!graph.Connections.Any(edge => edge.TargetNodeId == draw.Id && edge.TargetPortId == "drawMatrix" && FromOwner(edge.SourceNodeId)))
                throw new InvalidOperationException($"{name}: '{draw.Name}' does not follow the owner.");
    }

    public static void Run()
    {
        foreach (var name in new[] { "ReferenceMagicCircle", "SparkPortal", "ReferenceAura" }) RequireAtOwner(name, BundledSamples.Open(name));
        foreach (var name in BundledSamples.Names)
        {
            Console.WriteLine("Validating particle sample: " + name);
            var graph = BundledSamples.Open(name);
            GraphValidator.ValidateDocument(graph);
            if (name != "GpuDecalLights") RequireNoBareDecal(name, graph);
            using var saved = new MemoryStream(TestGraphs.Bytes(graph));
            if (LiberaFx.Services.Project.ProjectDocumentReader.LoadAsync(saved).GetAwaiter().GetResult().Graph.Seed != graph.Seed)
                throw new InvalidOperationException(name + " loses its seed when it is written.");
            // MCP libera_create_particle_sample pastes the sample into the open graph.
            var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(new LiberaFx.Models.Commands.UndoRedoManager());
            try { workspace.PasteDocument(graph, 40, 40); }
            catch (Exception error) { throw new InvalidOperationException($"{name} cannot be pasted: {error.Message}", error); }
            GraphValidator.Validate(workspace.CreateSnapshot());
            var package = SpawnableGroupPackage.Compile(graph);
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            if (bytes.Length == 0) throw new InvalidOperationException(name + " did not compile.");
            if (!SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Moved(graph))).AsSpan().SequenceEqual(bytes))
                throw new InvalidOperationException(name + ": a card that is only moved changes the exported file (#472).");
            // Core describes every draw as the engines do; a package that it refuses plays nowhere (#420).
            try { _ = MaterialMergeReport.Read(package, PreviewNativeLibrary.ResolveLibraryPath(), new Dictionary<Guid, string>()); }
            catch (InvalidOperationException error) { throw new InvalidOperationException($"{name}: no engine can play it: {error.Message}", error); }
            if (name is "CpuGlowTrails" or "ReferenceTrail")
            {
                // #149: a length-limited trail with world-pinned UVs.
                var config = System.Text.Encoding.UTF8.GetString(package.RootRenderConfiguration);
                var length = name == "CpuGlowTrails" ? "\"maxLength\":2.5" : "\"maxLength\":3";
                if (!config.Contains(length, StringComparison.Ordinal) || !config.Contains("\"uvMode\":\"tileWorld\"", StringComparison.Ordinal))
                    throw new InvalidOperationException(name + " must draw a Max Length trail with Tile (World) UVs.");
            }
            if (name == "CpuRibbonFaceCamera")
            {
                // A sample with ribbons only (#105): the particles are drawn by a CPU Ribbon Renderer, not a glow sprite.
                if (!System.Text.Encoding.UTF8.GetString(package.RootRenderConfiguration).Contains("\"rule\":\"chain\"", StringComparison.Ordinal))
                    throw new InvalidOperationException(name + " must draw its particles as a Chain ribbon.");
            }
            else if (name == "CpuSplineBeam")
            {
                using var render = JsonDocument.Parse(package.RootRenderConfiguration);
                if (!render.RootElement.GetProperty("cpuParticles").EnumerateArray().Any(draw => draw.TryGetProperty("kind", out var kind) && kind.GetString() == "ribbon" &&
                        draw.GetProperty("assetPath").GetString() == "builtin:procedural-material"))
                    throw new InvalidOperationException(name + " must draw its line as a ribbon with a Procedural Material.");
            }
            else if (name.StartsWith("Cpu", StringComparison.Ordinal) && name is not ("CpuMetaball" or "CpuWaterMagic"))
            {
                using var render = JsonDocument.Parse(package.RootRenderConfiguration);
                // #155: a sample's Direct Ribbon Renderer shares cpuParticles[]; the glow sprite is the first other entry.
                var cpuDraw = render.RootElement.GetProperty("cpuParticles").EnumerateArray().First(draw =>
                    !(draw.TryGetProperty("kind", out var kind) && kind.GetString() == "ribbon"));
                // A model names its Procedural Material by the id alone.
                if (!(cpuDraw.TryGetProperty("kind", out var drawn) && drawn.GetString() == "model") && cpuDraw.GetProperty("material").GetString() != "builtin:procedural-material" ||
                    cpuDraw.GetProperty("proceduralMaterial").GetGuid() == Guid.Empty)
                    throw new InvalidOperationException(name + " requires its procedural glow material.");
            }
            if (name == "HitFlash" && package.GameIoPorts.Count(port => port.Kind == GameIoPortKind.OutputProperty && port.Name.StartsWith(PostProcessModules.Prefix, StringComparison.Ordinal)) != 11)
            {
                throw new InvalidOperationException("HitFlash must give the post process its four modules, the size of the blur, the two falloffs and Fade Off Screen.");
            }
            if (name is "DistortionShockwave" or "DistortionTrailFade") RenderTargetSample(name, package);
            // #128 weather samples: the wrap volume draws with Camera bounds; the two camera-following ones read the
            // camera and the Owner Discontinuity properties (the native runs are in --camera-weather).
            if (name is "CameraRainVolume" or "CameraSnowFollow" or "CameraDustAhead")
            {
                using var render = JsonDocument.Parse(package.RootRenderConfiguration);
                var mode = render.RootElement.GetProperty("cpuParticles").EnumerateArray().Single().GetProperty("bounds").GetProperty("mode").GetString();
                var reads = package.GameIoPorts.Select(port => port.Name).ToArray();
                if (mode != (name == "CameraRainVolume" ? "camera" : "auto") ||
                    name != "CameraRainVolume" && !(reads.Contains(GameIoSchema.CurrentCameraProperty) && reads.Contains(GameIoSchema.DiscontinuityProperty)))
                    throw new InvalidOperationException(name + " must keep its bounds mode and camera / discontinuity inputs.");
            }
            if (name == "Fireworks" && (package.Templates.Count != 2 || package.DestroyRoutes.Count != 1 ||
                package.Templates.Any(template => template.CpuPrograms.Length == 0)))
                throw new InvalidOperationException("Fireworks must execute a launch-to-burst CPU particle lifecycle.");
            // Fluid 2D is its own node kind (#82): never a GPU Particle carrying a fluid.
            // #183: fluids and Flow Map Fields are stored in their scope's Local Field graph, never directly in the scope graph.
            if (graph.Nodes.Any(node => LocalFieldScopes.IsProvider(node.Kind)))
                throw new InvalidOperationException(name + " must keep its fluids in the Local Field graph.");
            foreach (var gpu in graph.Nodes.Concat(LiberaFx.Tests.LocalFieldTestGraphs.LocalGraph(graph)?.Nodes ?? []).Where(node => GpuParticleEditorService.IsGpu(node.Kind)))
                if ((gpu.Kind == GpuParticleEditorService.FluidKind) != (GpuParticleEditorService.ReadState(gpu).Fluid2D is not null))
                    throw new InvalidOperationException(name + " must keep fluids on Fluid 2D nodes and particles on GPU Particle nodes.");
            if (name == "GpuCurlTurbulence")
            {
                var node = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(graph).Nodes.Single(item => item.Kind.Value == "GpuParticle");
                var update = GpuParticleEditorService.ReadState(node).Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
                if (!update.Nodes.Any(item => item.Op == GpuOp.CurlNoise) ||
                    !update.Nodes.Any(item => item.Op == GpuOp.Turbulence) ||
                    !update.Writes.Any(item => item.Attribute == "Velocity") ||
                    !update.Writes.Any(item => item.Attribute == "Position"))
                {
                    throw new InvalidOperationException("GpuCurlTurbulence must use both noise operations to update particle motion.");
                }
            }
            if (name == "GpuFluidVelocity")
            {
                var producer = LiberaFx.Tests.LocalFieldTestGraphs.LocalGraph(graph)!.Nodes.Single(node => node.Kind == GpuParticleEditorService.FluidKind);
                var consumer = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(graph).Nodes.Single(node => node.Name == "Particles following fluid");
                var state = GpuParticleEditorService.ReadState(consumer);
                var update = state.Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
                if (GpuParticleEditorService.ReadState(producer).Fluid2D is null ||
                    !update.Nodes.Any(node => node.Op == GpuOp.WorldField && node.Resource == producer.Name && node.ComponentIndex == GpuWorldFields.Outputs["velocity"]) ||
                    !update.Nodes.Any(node => node.Op == GpuOp.WorldField && node.Resource == producer.Name && node.ComponentIndex == GpuWorldFields.Outputs["density"]) ||
                    !update.Writes.Any(write => write.Attribute == "Position"))
                {
                    throw new InvalidOperationException("GpuFluidVelocity must move particles with the Fluid 2D velocity field and glow by density.");
                }
            }
            if (name == "FluidSmoke")
            {
                // Pushed by of a Fluid 2D: the entry of the fluid has the index of the Air Field.
                using var gpu = JsonDocument.Parse(package.RootGpuPrograms);
                var fluids = gpu.RootElement.GetProperty("fluidPrograms");
                var table = WorldFieldTable.Extract(graph);
                if (fluids.GetArrayLength() != 1 || !fluids[0].TryGetProperty("pushedBy", out var index) ||
                    index.GetInt32() != table.Find("Air"))
                    throw new InvalidOperationException("FluidSmoke must be pushed by the Air Field.");
            }
            if (name == "FluidToonGround")
            {
                // #346: a ring with a drain in it, whose thickness a masked material turns into flat tones.
                var fluid = LiberaFx.Tests.LocalFieldTestGraphs.LocalGraph(graph)!.Nodes.Single(node => node.Kind == GpuParticleEditorService.FluidKind);
                var (settings, consumer) = (GpuParticleEditorService.ReadState(fluid).Fluid2D!, GpuParticleEditorService.ReadState(fluid).GeneratedConsumers!.Single());
                var material = graph.Nodes.Single(node => node.Id == consumer.TargetNodeId);
                if (settings.SourceRing <= 0 || settings.DrainStrength <= 0 || consumer.OutputId != "FieldOutput" || material.ChildGraph!.Nodes.All(node => node.GroupAsset?.Id != StandardModules.ToonShadingId))
                    throw new InvalidOperationException("FluidToonGround must show a ring of smoke with a drain through the group Toon Shading.");
            }
            if (name is "Fluid3DThickSmoke" or "Fluid3DExplosion")
            {
                // #349: lit by the scene, and it ends by itself: the source stops well before the group's Life Time does.
                var group = graph.Nodes.Single(node => node.Kind == GraphNodeKind.SpawnableGroup).ChildGraph!;
                var fluid = LiberaFx.Tests.LocalFieldTestGraphs.LocalGraph(group)!.Nodes.Single(node => node.Kind == GpuParticleEditorService.Fluid3DKind);
                var life = group.Nodes.Single(node => node.Kind.Value == "LifeTime").Parameters!.Single(parameter => parameter.Id == "seconds").Value.GetDouble();
                var settings = GpuParticleEditorService.ReadState(fluid).Fluid3D!;
                if (settings.Light?.Source != Fluid3DLightSource.Scene || settings.SourceSeconds <= 0 || settings.SourceSeconds > life / 2)
                    throw new InvalidOperationException(name + " must be lit by the scene and end by itself.");
            }
            else if (name.StartsWith("Fluid3D", StringComparison.Ordinal))
            {
                if (graph.Nodes.Any(node => node.Kind.Value == "GpuParticle")) throw new InvalidOperationException(name + " makes an old GPU Particle card; GPU particles are a Particle that runs on the GPU.");
                // Fluid 3D (fluid-3d.md §10): one fixed-kernel program per Fluid3D node in the GPU payload.
                using var gpu = JsonDocument.Parse(package.RootGpuPrograms);
                var volumes = gpu.RootElement.GetProperty("fluid3DPrograms");
                var producer = LiberaFx.Tests.LocalFieldTestGraphs.LocalGraph(graph)!.Nodes.Single(node => node.Kind == GpuParticleEditorService.Fluid3DKind);
                if (volumes.GetArrayLength() != 1 || volumes[0].GetProperty("nodeId").GetGuid() != producer.Id ||
                    GpuParticleEditorService.ReadState(producer).Fluid3D is null || GpuParticleEditorService.ReadState(producer).Fluid2D is not null)
                    throw new InvalidOperationException(name + " must deliver its Fluid 3D node as one fluid3DPrograms entry.");
                var settings = GpuParticleEditorService.ReadState(producer).Fluid3D!;
                // #399: what the patches of foam are born from, and the surface they stay on, are of the one water.
                if (name is "Fluid3DSprayFoam" or "Fluid3DRockingTank" && (!graph.Nodes.Any(node => node.Name == "Foam patches") || settings.Model != Fluid3DModel.Water))
                    throw new InvalidOperationException(name + " must have patches of foam on its water.");
                // #498: a closed tank; only the wind Field, whose strength is a wire, moves the water.
                if (name == "Fluid3DRockingTank" && (settings.SourceEnabled || !volumes[0].TryGetProperty("pushedBy", out _) ||
                        !LiberaFx.Tests.LocalFieldTestGraphs.LocalGraph(graph)!.Connections.Any(wire => wire.TargetPortId == "strength")))
                    throw new InvalidOperationException("Fluid3DRockingTank must be closed and pushed by a Field whose strength changes.");
                // #528: a shape fills the smoke, and nothing is simulated.
                if (name == "Fluid3DCloud" && (!settings.Still || settings.Light?.Source != Fluid3DLightSource.Scene || !volumes[0].TryGetProperty("filledBy", out _)))
                    throw new InvalidOperationException("Fluid3DCloud must stand still, filled by a Field and lit by the scene.");
                if (name == "Fluid3DParticles")
                {
                    var consumer = LiberaFx.Converter.Cpu.RunsOnLowering.Lower(graph).Nodes.Single(node => node.Kind.Value == "GpuParticle");
                    var update = GpuParticleEditorService.ReadState(consumer).Program.Kernels.Single(kernel => kernel.Stage == KernelStage.Update);
                    if (!new[] { "velocity", "density" }.All(output => update.Nodes.Any(node => node.Op == GpuOp.WorldField &&
                            node.Resource == producer.Name && node.ComponentIndex == GpuWorldFields.Outputs[output])) ||
                        gpu.RootElement.GetProperty("programs").GetArrayLength() != 1 || !volumes[0].TryGetProperty("fieldGrid", out _))
                        throw new InvalidOperationException("Fluid3DParticles must read the velocity and the density of its fluid by name.");
                }
                if (name == "Fluid3DWorldField")
                {
                    var volume = volumes[0];
                    var table = WorldFieldTable.Extract(graph);
                    if (!volume.TryGetProperty("pushedBy", out var index) || index.GetInt32() != table.Find("Pull") ||
                        !volume.TryGetProperty("fieldSource", out var source) ||
                        source.GetProperty("tags")[0].GetString() != "Libera.Smoke" || source.GetProperty("cell").GetDouble() != .1)
                        throw new InvalidOperationException("Fluid3DWorldField must be pushed by Pull and publish Libera.Smoke through readback.");
                }
            }
        }
        PointSetCompilationTests.Run();
        foreach (var name in GameEffects.Names)
        {
            Console.WriteLine("Validating game effect template: " + name);
            var graph = GameEffects.Create(name, duration: GameEffects.DefaultDuration(name));
            GraphValidator.ValidateDocument(graph);
            _ = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            if (name is "Rain" or "Snow") WeatherSpawnFollowsEmitter(name, graph);
            // Two of them in one document: each keeps shapes of its own, and each is one undo step.
            var history = new LiberaFx.Models.Commands.UndoRedoManager();
            var workspace = new LiberaFx.ViewModels.Graph.GraphWorkspaceViewModel(history);
            workspace.PasteDocument(graph, 40, 40);
            var once = workspace.CreateSnapshot();
            workspace.PasteDocument(graph, 40, 900);
            var shapes = workspace.PointSetNames();
            if (shapes.Distinct().Count() != shapes.Count || shapes.Count != 2 * PointSetTable.Names(graph).Count() ||
                shapes.Any(shape => workspace.PointSetUses(shape) != 1))
                throw new InvalidOperationException(name + ": a second copy needs shapes of its own, each with one reader: " + string.Join(", ", shapes));
            if (!history.Undo() || !GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), once))
                throw new InvalidOperationException(name + ": pasting a template must be one undo step.");
        }
        ReferenceEffects();
        SwordTrailAtThirtyFrames();
        SparkPortalTests.Run(); // #557
        ScanDomeTests.Run(); // #476
        WaterMagicTests.Run(); // #489
        ToonSmokeTests.Run(); // #468
        WeatherSampleTests.Run(); // #163
    }

    // #287: in a game with 30 frames a second the blade's emitter stands at one place in each frame. Two particles there would fold the ribbon.
    private static void SwordTrailAtThirtyFrames()
    {
        var library = LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath();
        var report = LiberaFx.Services.Preview.EffectStatisticsMeasurement.Measure(BundledSamples.Open("SwordTrail"), library, 1, 30);
        var blade = report.Systems.Single(system => system.Name.Contains("Blade", StringComparison.Ordinal));
        if (blade.PeakParticles is < 6 or > 9) // 0.24 s of life
            throw new InvalidOperationException($"SwordTrail: one particle in each frame, but {blade.PeakParticles} live at 30 frames a second.");
    }

    // Every Fluid 3D of the graph with this exposure compensation (docs/design/fluid-3d.md §5.3).
    private static GraphSnapshot WithExposureCompensation(GraphSnapshot graph, float value) => WithState(graph, state =>
        state.Fluid3D is { } fluid ? state with { Fluid3D = fluid with { ExposureCompensation = value } } : null);

    // The graph whose fluids no Field pushes.
    private static GraphSnapshot Unpushed(GraphSnapshot graph) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node with
        {
            ChildGraph = node.ChildGraph is { } child ? Unpushed(child) : null,
            Parameters = node.Parameters is null ? null : [.. node.Parameters.Where(parameter => parameter.Id != FluidPushes.Pin)]
        })]
    };

    // The graph with other settings in its GPU cards; null leaves a card as it is.
    private static GraphSnapshot WithState(GraphSnapshot graph, Func<GpuEditorState, GpuEditorState?> change) => graph with
    {
        Nodes = [.. graph.Nodes.Select(node =>
        {
            if (node.ChildGraph is { } child) node = node with { ChildGraph = WithState(child, change) };
            if (node.Parameters?.Any(parameter => parameter.Id == GpuParticleEditorService.ParameterId) != true ||
                GpuParticleEditorService.ReadState(node) is not { } state || change(state) is not { } next) return node;
            return CardEmission.WithState(node, next);
        })]
    };

    // #163: the reference effects (Effect Graph, with the shapes it emits from in the Attribute Graph) run on the native runtime: every layer makes particles within its
    // capacity, nothing is dropped, and no Field / Topology graph or other attribute is used.
    private static void ReferenceEffects()
    {
        var library = LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath();
        foreach (var name in BundledSamples.Names.Where(name => name.StartsWith("Reference", StringComparison.Ordinal)))
        {
            var graph = BundledSamples.Open(name);
            if (Layers(graph))
                throw new InvalidOperationException(name + " must use the Effect Graph and shapes only (no Field or Topology graph, no other attribute).");
            var report = LiberaFx.Services.Preview.EffectStatisticsMeasurement.Measure(graph, library, 1);
            var silent = report.Systems.Where(system => system.PeakParticles == 0).Select(system => system.Name).ToArray();
            if (report.PeakCpuParticles == 0 || silent.Length > 0 || report.HasDrops)
                throw new InvalidOperationException($"{name}: every layer must make particles without drops (silent: " +
                    string.Join(", ", silent) + "; " + string.Join("; ", report.Lines()) + ").");
            // #170: each layer is a short module stack (a module counts as one node), started by Initialize Particle.
            foreach (var layer in graph.Nodes.Where(node => CpuParticleSchema.IsContainer(node.Kind)))
            {
                var stages = layer.ChildGraph!.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) is "CpuParticleSpawn" or "CpuParticleUpdate").ToArray();
                var nodes = stages.Sum(stage => stage.ChildGraph!.Nodes.Count);
                if (nodes > 20 || !stages.Any(stage => stage.ChildGraph!.Nodes.Any(node =>
                        node.GroupAsset?.Id == StandardModules.InitializeParticleId)))
                    throw new InvalidOperationException($"{name} / {layer.Name}: a layer is a short module stack ({nodes} stage nodes) with Initialize Particle.");
            }
            Console.WriteLine($"Reference effect {name}: {report.Systems.Count} layers, peak {report.PeakCpuParticles} particles, " +
                              $"{report.AdvanceAverageMs:0.000} ms a frame.");
        }
        static bool Layers(GraphSnapshot graph) => graph.Nodes.Any(node =>
            node.Kind.Value == GraphLayers.AttributeLayerKind && !node.ChildGraph!.Nodes.All(ShapeCards.IsModel) || node.Kind.Value is "FieldLayer" or "TopologyLayer" or "LocalFieldLayer" ||
            !ShapeCards.IsModel(node) && node.ChildGraph is { } child && Layers(child));
    }

    // #148: the weather box is in the emitter's local space. Spawn position = Emit from Shape that follows the
    // emitter, and the default "start at the emitter" nodes are gone, not left unconnected.
    private static void WeatherSpawnFollowsEmitter(string name, GraphSnapshot graph)
    {
        static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot scope) =>
            scope.Nodes.SelectMany(node => node.ChildGraph is { } child ? All(child).Prepend(node) : [node]);
        var spawn = All(graph).Single(node => CpuParticleSchema.Name(node.Kind) == "CpuParticleSpawn").ChildGraph!;
        GraphNodeSnapshot[] Of(string kind) => spawn.Nodes.Where(node => CpuParticleSchema.Name(node.Kind) == kind).ToArray();
        var output = Of("CpuParticleAttributesOutput").Single();
        var box = spawn.Nodes.Where(node => node.Kind.Value == EmitShapes.NodeKind).ToArray();
        if (Of("DecomposeTransform").Length != 0 || Of("CpuParticleEmitterInput").Length != 0 || box.Length != 1 ||
            box[0].Parameters!.Single(value => value.Id == "followEmitter").Value.ValueKind != System.Text.Json.JsonValueKind.True)
            throw new InvalidOperationException(name + ": the Spawn graph must place the box with one Emit from Shape that follows the emitter.");
        bool Wired(Guid source, Guid target, string port) =>
            spawn.Connections.Any(edge => edge.SourceNodeId == source && edge.TargetNodeId == target && edge.TargetPortId == port);
        if (!Wired(box[0].Id, output.Id, "position") ||
            spawn.Connections.Count(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "position") != 1)
            throw new InvalidOperationException(name + ": Spawn position must be the place in the box.");
        var orphan = spawn.Nodes.FirstOrDefault(node => node.Id != output.Id &&
            !spawn.Connections.Any(edge => edge.SourceNodeId == node.Id || edge.TargetNodeId == node.Id));
        if (orphan is not null) throw new InvalidOperationException(name + ": '" + orphan.Name + "' is not connected in the Spawn graph.");
    }

    // #132 render target samples: every renderer draws into the Distortion slot with a Procedural Material (the ring,
    // the fade factor); the trail's fade quad draws first in the slot with Slot blend Multiply, the trail after it.
    private static void RenderTargetSample(string name, SpawnableGroupPackage package)
    {
        using var render = JsonDocument.Parse(package.RootRenderConfiguration);
        var draws = render.RootElement.GetProperty("cpuParticles").EnumerateArray()
            .OrderBy(draw => draw.GetProperty("target").GetProperty("order").GetInt32()).ToArray();
        if (draws.Length != (name == "DistortionTrailFade" ? 2 : 1) ||
            draws.Any(draw => draw.GetProperty("target").GetProperty("kind").GetString() != "renderTexture" ||
                draw.GetProperty("target").GetProperty("slot").GetString() != "Distortion" ||
                draw.GetProperty("proceduralMaterial").GetGuid() == Guid.Empty) ||
            !render.RootElement.GetProperty(RenderTargetCompilation.SlotsProperty).EnumerateArray()
                .Select(slot => slot.GetString()).SequenceEqual(["Distortion"]))
            throw new InvalidOperationException(name + " must draw only into the Distortion slot with Procedural Materials.");
        if (name != "DistortionTrailFade") return;
        if (!draws[0].GetProperty("target").TryGetProperty("blend", out var blend) || blend.GetString() != "Multiply" ||
            draws[1].GetProperty("target").TryGetProperty("blend", out _) ||
            draws[0].GetProperty("target").GetProperty("order").GetInt32() == draws[1].GetProperty("target").GetProperty("order").GetInt32())
            throw new InvalidOperationException("DistortionTrailFade must draw its Multiply fade quad first in the slot, then the trail with the slot's blend.");
    }
}
