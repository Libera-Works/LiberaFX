using System.Reflection;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Platform;
using Avalonia.Platform.Storage;
using LiberaFx;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Crash;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Windows;

internal static class Program
{
    private static void InitializeIsolatedUi()
    {
        var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
        if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
            throw new ArgumentException("Use an isolated absolute data root.");
        AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
    }

    // Pumps the UI thread until an async UI suite finishes (or times out), then surfaces its result.
    private static void RunOnUiThread(Task task, TimeSpan limit, string timeoutMessage)
    {
        var frame = new Avalonia.Threading.DispatcherFrame();
        var timedOut = false;
        using var timeout = Avalonia.Threading.DispatcherTimer.RunOnce(() =>
        {
            timedOut = true;
            frame.Continue = false;
        }, limit);
        _ = task.ContinueWith(_ => Avalonia.Threading.Dispatcher.UIThread.Post(() => frame.Continue = false),
            TaskScheduler.Default);
        if (!task.IsCompleted) Avalonia.Threading.Dispatcher.UIThread.PushFrame(frame);
        if (timedOut) throw new TimeoutException(timeoutMessage);
        task.GetAwaiter().GetResult();
    }

    /// <summary>#430: which liberafx_native this run loaded, so that a stale one is seen (Tools/liberatools/suite_run.py says which one it built).</summary>
    private static void TellNativeLibrary()
    {
        using var process = System.Diagnostics.Process.GetCurrentProcess();
        foreach (System.Diagnostics.ProcessModule module in process.Modules)
            if (Path.GetFileNameWithoutExtension(module.FileName).EndsWith("liberafx_native", StringComparison.OrdinalIgnoreCase))
                Console.WriteLine($"liberafx_native loaded: {module.FileName}, SHA-256 {Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(module.FileName)))[..12]}");
    }

    [STAThread]
    private static void Main(string[] args)
    {
        // The suites drive the timeline themselves; an engine connecting must not start it (#113).
        LiberaFx.ViewModels.Main.MainViewModel.AutoPlayOnEngineConnect = false;
        // Preview listeners stay on loopback, so no test build asks for firewall permission; editors and engines
        // this process starts inherit it.
        Environment.SetEnvironmentVariable("LIBERAFX_PREVIEW_LOOPBACK_ONLY", "1");
        // Suites run side by side and their windows take the OS activation from each other; keyboard focus must not
        // follow it (see InProcessInput.HoldFocusAcrossActivation).
        InProcessInput.HoldFocusAcrossActivation();
        // #201: the samples that read shared Point Set names compile against a registry that has them.
        LiberaFx.Models.Graph.SharedPointNames.Current = LiberaFx.Services.Samples.ParticleSamples.AllSharedNames;
        try { MainCore(args); }
        catch (Exception ex) { Console.Error.WriteLine(ex); Environment.ExitCode = 1; }
        finally { TellNativeLibrary(); CompleteTestApplication(); }
    }

    private static void CompleteTestApplication()
    {
        if (Application.Current is not App app) return;
        var field = typeof(App).GetField("_crashReports", BindingFlags.Instance | BindingFlags.NonPublic);
        if (field?.GetValue(app) is not LiberaFx.Services.Crash.CrashReportLifecycle reports) return;
        reports.CompleteCleanExit();
        reports.Dispose();
        field.SetValue(app, null);
    }

    private static void MainCore(string[] args)
    {
        if (args is ["--emission-ui"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CpuParticleFlowTests.Run();
            Console.WriteLine("Emission UI: card navigation, measured layout, history and persistence passed.");
            return;
        }
        if (args is ["--emission-graphs", var emissionDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.EmissionGraphTests.Run(emissionDirectory);
            LiberaFx.Tests.TemporalGraphTests.Run(emissionDirectory);
            return;
        }
        if (args is ["--particle-benchmark-fixtures", var benchmarkDirectory])
        {
            InitializeIsolatedUi();
            ParticleBenchmarkFixtures.Write(benchmarkDirectory);
            return;
        }
        if (args is ["--vm-ir-variants", var irVariantDirectory, ..])
        {
            InitializeIsolatedUi();
            VmIrReportTool.Variants(irVariantDirectory, args[2..]);
            return;
        }
        if (args is ["--vm-ir-report", var irReportDirectory])
        {
            InitializeIsolatedUi();
            VmIrReportTool.Run(irReportDirectory);
            return;
        }
        if (args is ["--engine-comparison-fixtures", var comparisonDirectory])
        {
            InitializeIsolatedUi();
            EngineComparisonFixtures.Write(comparisonDirectory);
            return;
        }
        if (args is ["--regenerate-samples", var regeneratedSamples])
        {
            InitializeIsolatedUi();
            SampleRegeneration.Run(regeneratedSamples);
            return;
        }
        if (args is ["--show-graph", var shownProject, var shownPath, var shownImage])
        {
            InitializeIsolatedUi();
            GraphFlowLayoutTests.Show(shownProject, shownPath, shownImage);
            return;
        }
        if (args is ["--graph-open-times", var openedProject, var openedPath])
        {
            InitializeIsolatedUi();
            GraphFlowLayoutTests.OpenTimes(openedProject, openedPath);
            return;
        }
        if (args is ["--graph-open-times", var warmProject, var warmPath, "cards-before"])
        {
            InitializeIsolatedUi();
            GraphFlowLayoutTests.OpenTimes(warmProject, warmPath, cardsBefore: true);
            return;
        }
        if (args is ["--card-sizes", var cardSizePart])
        {
            InitializeIsolatedUi();
            _ = new LiberaFx.Services.Settings.ThemeSettingsService();
            GraphFlowLayoutTests.VerifyCardSizes(int.Parse(cardSizePart));
            return;
        }
        if (args is ["--relayout-samples", var relayoutFolder])
        {
            SampleRegeneration.Relayout(relayoutFolder);
            return;
        }
        if (args is ["--regenerate-modules", var moduleFolder])
        {
            SampleRegeneration.RunModules(moduleFolder);
            return;
        }
        if (args is ["--regenerate-samples", var particleSampleFolder, _, ..])
        {
            InitializeIsolatedUi();
            SampleRegeneration.RunParticleSamples(particleSampleFolder, args[2..]);
            return;
        }
        if (args is ["--write-authoring-samples", var authoringSampleOutput])
        {
            InitializeIsolatedUi();
            Directory.CreateDirectory(authoringSampleOutput);
            foreach (var name in LiberaFx.Services.Samples.ParticleSamples.Names)
            {
                using var buffer = new MemoryStream();
                LiberaFx.Services.Samples.ParticleSamples.SaveAsync(buffer, name).GetAwaiter().GetResult();
                File.WriteAllBytes(Path.Combine(authoringSampleOutput, name + ".lfxproj"), buffer.ToArray());
            }
            return;
        }
        if (args is ["--burst-signals"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.BurstSignalTests.Run(Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY")!);
            return;
        }
        if (args is ["--playback-table"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PlaybackTableTests.Run(Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY")!);
            return;
        }
        if (args is ["--sample-spawn-sources"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SampleSpawnSourceTests.Run();
            return;
        }
        if (args is ["--picture-sequence"])
        {
            PictureSequenceTests.Run();
            return;
        }
        if (args is ["--fluid-pictures"])
        {
            InitializeIsolatedUi();
            FluidPicturesTests.Run();
            return;
        }
        if (args is ["--write-pictures-documentation", var writtenPicturesDirectory])
        {
            InitializeIsolatedUi();
            WritePicturesTests.Capture(writtenPicturesDirectory);
            return;
        }
        if (args is ["--written-picture-sprite"] or ["--written-picture-sprite", _])
        {
            InitializeIsolatedUi();
            WrittenPictureSpriteTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--write-pictures"])
        {
            InitializeIsolatedUi();
            WritePicturesTests.Run();
            return;
        }
        if (args is ["--write-pictures-timings"]) // by hand, under the lock "measure"
        {
            InitializeIsolatedUi();
            WritePicturesTests.Timings();
            return;
        }
        if (args is ["--preview-pictures"])
        {
            InitializeIsolatedUi();
            PreviewPicturesTests.Run();
            return;
        }
        if (args is ["--event-points"])
        {
            PointSetCompilationTests.RunEventPoints();
            return;
        }
        if (args is ["--even-directions"]) // #347
        {
            PointSetCompilationTests.RunEvenDirections();
            return;
        }
        if (args is ["--event-burst"]) // #347
        {
            PointSetCompilationTests.RunEventBurst();
            return;
        }
        if (args is ["--particle-sample-fixtures", var sampleFixtures])
        {
            InitializeIsolatedUi();
            ParticleSamplesTests.WriteFixtures(sampleFixtures);
            return;
        }
        if (args is ["--bundled-samples"])
        {
            InitializeIsolatedUi();
            SampleRegeneration.Compare();
            return;
        }
        if (args is ["--particle-samples"])
        {
            InitializeIsolatedUi();
            ParticleSamplesTests.Run();
            return;
        }
        if (args is ["--history-archives"])
        {
            InitializeIsolatedUi();
            UndoHistoryArchiveTests.Run();
            return;
        }
        if (args is ["--undo-history-file", ..] && args.Length <= 2)   // with a file of states: measures that history
        {
            InitializeIsolatedUi();
            UndoHistoryFileTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--mcp-authoring-transitions"])
        {
            InitializeIsolatedUi();
            McpAuthoringTransitionTests.Run();
            GraphUxTests.Run();
            GraphRerouteTests.Run();
            return;
        }
        if (args is ["--geometry-plan-writer"])
        {
            LiberaFx.Tests.GeometryPlanWriterTests.Run(GodotPackagePreviewTests.FindRepositoryRoot());
            return;
        }
        if (args is ["--procedural-resources"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ProceduralResourceTests.Run();
            LiberaFx.Tests.ModelInPlanTests.Run();
            return;
        }
        if (args is ["--procedural-program-bytes"] or ["--procedural-program-fixture" or "--geometry-plan-fixture", _])
        {
            InitializeIsolatedUi();
            if (args.Length == 2) ProceduralProgramBytesTests.Run(args[0] == "--geometry-plan-fixture", args[1]);
            else ProceduralProgramBytesTests.Run();
            return;
        }
        if (args is ["--pixel-programs"] or ["--pixel-programs" or "--pixel-program-fixture", _])
        {
            InitializeIsolatedUi();
            var repository = GodotPackagePreviewTests.FindRepositoryRoot();
            if (args[0] == "--pixel-program-fixture") LiberaFx.Tests.PixelProgramCompilerTests.WriteFixture(args[1]);
            else if (args.Length == 2) LiberaFx.Tests.PixelProgramCompilerTests.Write(repository, args[1]);
            else
            {
                LiberaFx.Tests.PixelProgramCompilerTests.Run(repository);
                LiberaFx.Tests.PixelProgramOptimiserTests.Run(repository);
            }
            return;
        }
        if (args is ["--procedural-graphs"])
        {
            InitializeIsolatedUi();
            ProceduralGraphTests.Run();
            CardGraphTests.Run();
            LiberaFx.Tests.PictureTextureTests.Run();
            LiberaFx.Tests.NormalSlotTests.Run();
            return;
        }
        if (args is ["--breath-lightning-samples"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.BreathLightningSampleTests.Run();
            return;
        }
        // With a folder it also writes the picture of docs/site/simple-flame.md there.
        if (args is ["--small-flames"] or ["--small-flames", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SmallFlameTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--flame-samples"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.FlameSampleTests.Run();
            return;
        }
        if (args is ["--fluid-material"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.FluidMaterialTests.Run();
            return;
        }
        // #542; with a folder it measures large snow crystals and saves their pictures there.
        if (args is ["--snow-crystals"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SnowCrystalTests.Run();
            return;
        }
        if (args is ["--snow-crystals", var snowFolder, var snowSeed, var snowKind, var snowCells, var snowCount])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SnowCrystalTests.Draw(snowFolder, int.Parse(snowSeed), int.Parse(snowKind), int.Parse(snowCells), int.Parse(snowCount));
            return;
        }
        if (args is ["--picture-repeats"] or ["--picture-repeats", _])
        {
            InitializeIsolatedUi();
            if (args.Length > 1) LiberaFx.Tests.PictureRepeatTests.Measure(args[1]);
            else LiberaFx.Tests.PictureRepeatTests.Run();
            return;
        }
        if (args is ["--picture-nodes"] or ["--picture-nodes", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PictureNodeTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        // #363; with a folder it also saves the pictures of the samples there.
        if (args is ["--reference-pictures"] or ["--reference-pictures", _])
        {
            InitializeIsolatedUi();
            ReferencePictureTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--noise-card"] or ["--noise-card", _])
        {
            InitializeIsolatedUi();
            NoiseCardTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--distance-to-lines"] or ["--distance-to-lines", _])
        {
            InitializeIsolatedUi();
            DistanceToLinesTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--tile-card"] or ["--tile-card", _])
        {
            InitializeIsolatedUi();
            TileCardTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--picture-node-controls"] or ["--picture-node-controls", _])
        {
            InitializeIsolatedUi();
            PictureNodeControlTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--procedural-local-preview"])
        {
            InitializeIsolatedUi();
            ProceduralTexturePreviewTests.Run();
            return;
        }
        if (args is ["--procedural-fixtures", var proceduralDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ProceduralResourceTests.WriteFixtures(proceduralDirectory);
            return;
        }
        if (args is ["--local-field-kinds"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.WorldFieldTests.LocalKinds();
            LiberaFx.Tests.WorldFieldTests.ParticleFields();
            Console.WriteLine("Local Field kinds: places, the Local Field graph editor, the Field table and CPU package Local Field table, the scope rule, native CPU values equal to World Fields, GPU reads and Particle Fields passed.");
            return;
        }
        if (args is ["--emit-patterns"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.EmitPatternEditorTests.Run();
            return;
        }
        if (args is ["--local-topology"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.LocalTopologyTests.Run();
            return;
        }
        if (args is ["--local-field"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.LocalFieldTests.Run();
            return;
        }
        if (args is ["--fluid-2d"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.Fluid2DAuthoringTests.Run();
            return;
        }
        if (args is ["--direct-draw-fixture", var directDrawPath, ..] && args.Length <= 3)
        {
            InitializeIsolatedUi();
            File.WriteAllBytes(directDrawPath, LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(
                LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(args is [.., "shrink"]
                    ? LiberaFx.Tests.DirectDrawShrinkTests.Graph()
                    : args is [.., "animation"] ? LiberaFx.Tests.VertexAnimationTests.Moving()
                    : args is [.., "gpu-animation"] ? LiberaFx.Tests.VertexAnimationTests.MovingOnGpu()
                    : LiberaFx.Tests.DirectDrawTests.Sample(out _, args.Length == 3 ? args[2] : "sprite"))));
            return;
        }
        if (args is ["--gpu-model"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuModelRendererTests.Run();
            return;
        }
        if (args is ["--gpu-modules"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuModuleTests.Run();
            return;
        }
        if (args is ["--visual-check-fixtures", var visualCheckDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.VisualCheckFixtures.Write(visualCheckDirectory);
            return;
        }
        if (args is ["--project-shader"])
        {
            InitializeIsolatedUi();
            ProjectShaderTests.Run();
            return;
        }
        if (args is ["--ease-speeds", .. var easePictures])
        {
            InitializeIsolatedUi();
            EaseSpeedsTests.Run(easePictures is [var easeFolder] ? easeFolder : null);
            return;
        }
        if (args is ["--operation-differences"] or ["--operation-differences", _])
        {
            LiberaFx.Tests.OperationDifferenceTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--node-pack-cpu"])
        {
            InitializeIsolatedUi();
            NodePackCpuTests.Run();
            return;
        }
        if (args is ["--shipped-samples"])
        {
            ShippedSampleTests.Run();
            return;
        }
        if (args is ["--node-pack-sample"] or ["--node-pack-sample", _])
        {
            InitializeIsolatedUi();
            if (args.Length > 1) NodePackSampleTests.Write(args[1]);
            else NodePackSampleTests.Run();
            return;
        }
        if (args is ["--node-pack-handler-sample"] or ["--node-pack-handler-sample", _])
        {
            InitializeIsolatedUi();
            if (args.Length > 1) NodePackHandlerSampleTests.Write(args[1]);
            else NodePackHandlerSampleTests.Run();
            return;
        }
        if (args is ["--project-shader-timing-fixtures", var projectShaderBenchmark])
        {
            InitializeIsolatedUi();
            ProjectShaderTests.WriteBenchmark(projectShaderBenchmark);
            return;
        }
        if (args is ["--project-shader-fixtures", var projectShaderDirectory])
        {
            InitializeIsolatedUi();
            ProjectShaderTests.WriteFixtures(projectShaderDirectory);
            return;
        }
        if (args is ["--gpu-modules-fixtures", var gpuModulesDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuModuleTests.WriteFixtures(gpuModulesDirectory);
            return;
        }
        if (args is ["--project-renderers"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ProjectRendererTests.Run();
            return;
        }
        if (args is ["--many-renderers"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ManyRenderersTests.Run();
            return;
        }
        if (args is ["--light-renderer"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.LightRendererTests.Run();
            return;
        }
        if (args is ["--radial-blur-renderer"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.RadialBlurRendererTests.Run();
            return;
        }
        if (args is ["--decal-renderer"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.DecalRendererTests.Run();
            return;
        }
        if (args is ["--metaball"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.MetaballRendererTests.Run();
            return;
        }
        if (args is ["--gpu-constraints"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuConstraintTests.Run();
            return;
        }
        if (args is ["--gpu-constraint-fixtures", var constraintDir])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuConstraintTests.WriteFixtures(constraintDir);
            return;
        }
        if (args is ["--metaball-fixture", var metaballDir])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.MetaballRendererTests.WriteFixtures(metaballDir);
            return;
        }
        if (args is ["--driven-model-material"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.DrivenModelMaterialTests.Run();
            return;
        }
        if (args is ["--driven-model-material-fixture", var drivenModelPath])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.DrivenModelMaterialTests.WriteFixture(drivenModelPath);
            return;
        }
        if (args is ["--gpu-particle-sort-fixture", var gpuSortPath])
        {
            LiberaFx.Tests.ParticleSortTests.WriteFixture(gpuSortPath);
            return;
        }
        if (args is ["--material-parameter-fixtures", var materialParameterPath])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.MaterialParameterFixtures.Write(materialParameterPath);
            return;
        }
        if (args is ["--material-parameters"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.MaterialParameterFixtures.Run();
            Console.WriteLine("PASS material parameters (pins, package entries, refusals)");
            return;
        }
        if (args is ["--gpu-model-fixture", var gpuModelPath])
        {
            InitializeIsolatedUi();
            File.WriteAllBytes(gpuModelPath, LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(
                LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(LiberaFx.Tests.GpuModelRendererTests.Sample(out _))));
            File.WriteAllBytes(Path.ChangeExtension(gpuModelPath, ".mirrored.lfxp"), LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(
                LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(LiberaFx.Tests.GpuModelRendererTests.MirroredSample())));
            return;
        }
        if (args is ["--gpu-procedural-model-fixture", var gpuProceduralModelPath])
        {
            InitializeIsolatedUi();
            File.WriteAllBytes(gpuProceduralModelPath, LiberaFx.Converter.Cpu.SpawnableGroupPackageBinary.Serialize(
                LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(LiberaFx.Tests.GpuModelRendererTests.ProceduralSample(out _))));
            return;
        }
        if (args is ["--direct-draw"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.DirectDrawTests.Run();
            return;
        }
        if (args is ["--fluid-3d"])
        {
            LiberaFx.Tests.Fluid3DTests.Run();
            return;
        }
        if (args is ["--fluid-3d-fixtures", var fluid3DDirectory])
        {
            LiberaFx.Tests.Fluid3DTests.WriteFixtures(fluid3DDirectory);
            return;
        }
        if (args is ["--fluid-2d-fixtures", var fluidDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.Fluid2DAuthoringTests.WriteFixtures(fluidDirectory);
            return;
        }
        if (args is ["--fluid-2d-documentation"] or ["--fluid-2d-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, LiberaFx.Tests.Fluid2DAuthoringTests.Capture);
            return;
        }
        if (args is ["--gpu-documentation"] or ["--gpu-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, GpuDocumentationCapture.Capture);
            return;
        }
        if (args is ["--point-set-documentation"] or ["--point-set-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, PointSetDocumentationCapture.Capture);
            return;
        }
        if (args is ["--ribbon-documentation"] or ["--ribbon-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, RibbonDocumentationCapture.Capture);
            return;
        }
        if (args is ["--editor-documentation"] or ["--editor-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, EditorDocumentationCapture.Capture);
            return;
        }
        if (args is ["--cpu-particle-documentation"] or ["--cpu-particle-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, CpuParticleDocumentationCapture.Capture);
            return;
        }
        if (args is ["--procedural-documentation"] or ["--procedural-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, ProceduralDocumentationCapture.Capture);
            return;
        }
        if (args is ["--feature-documentation"] or ["--feature-documentation", _])
        {
            RunDocumentationCapture(args.Length > 1 ? args[1] : null, FeatureDocumentationCapture.Capture);
            return;
        }
        if (args is ["--spark-portal"])
        {
            InitializeIsolatedUi();
            SparkPortalTests.Run();
            return;
        }
        if (args is ["--energy-ball"] or ["--energy-ball", _])
        {
            InitializeIsolatedUi();
            EnergyBallTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--noise-documentation", var noiseDocumentationDirectory])
        {
            InitializeIsolatedUi();
            NoiseDocumentationCapture.Capture(noiseDocumentationDirectory);
            return;
        }
        if (args is ["--all-documentation", var allDocumentationDirectory])
        {
            InitializeIsolatedUi();
            AllDocumentationCapture.Capture(allDocumentationDirectory);
            return;
        }
        if (args is ["--render-graph-fixtures", var renderGraphFixtures])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.RenderGraphTests.WriteFixtures(renderGraphFixtures);
            return;
        }
        if (args is ["--render-graph"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.RenderGraphTests.Run();
            LiberaFx.Tests.RenderParticleCustomTests.Run();
            LiberaFx.Tests.GpuRibbonValuesTests.Run();
            return;
        }
        if (args is ["--topology-fixtures", var topologyDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.TopologyLayerTests.WriteFixtures(topologyDirectory);
            return;
        }
        if (args is ["--third-party-notices"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ThirdPartyNoticesTests.Run();
            return;
        }
        if (args is ["--connection-rule"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ConnectionRuleTests.Run();
            return;
        }
        if (args is ["--node-availability"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.NodeAvailabilityTests.Run();
            return;
        }
        if (args is ["--host-point-sets"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.HostPointSetTests.Run();
            return;
        }
        if (args is ["--kernel-conversion", ..])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.KernelConversionTests.Run(args.ElementAtOrDefault(1), args.ElementAtOrDefault(2));
            return;
        }
        if (args is ["--particle-parity"] or ["--particle-parity", "write" or "list"])
        {
            InitializeIsolatedUi();
            if (args is [_, "list"]) LiberaFx.Tests.ParticleParityTests.List();
            else LiberaFx.Tests.ParticleParityTests.Run(write: args.Length > 1);
            return;
        }
        if (args is ["--node-places-export"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.NodePlacesExportTests.Run();
            return;
        }
        if (args is ["--constrain-points"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ConstrainPointsTests.Run();
            return;
        }
        if (args is ["--copied-material"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CopiedMaterialTests.Run();
            return;
        }
        if (args is ["--surface-edges"])
        {
            LiberaFx.Tests.SurfaceEdgesTests.Run();
            return;
        }
        if (args is ["--point-set-sort"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PointSetSortTests.Run();
            return;
        }
        if (args is ["--custom-topology"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.TopologyLayerTests.RunCustom();
            return;
        }
        if (args is ["--topology"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.TopologyLayerTests.Run();
            LiberaFx.Tests.ViewSmokeTests.VerifyParticleTopologyEditorView();
            return;
        }
        if (args is ["--morph-color"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.MorphColorTests.Run();
            return;
        }
        if (args is ["--morph-color-fixtures", var morphColorDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.MorphColorTests.WriteFixtures(morphColorDirectory);
            return;
        }
        if (args is ["--conversion-chain", .. { Length: < 2 } pictures]) // a folder for pictures of the report and of a sealed card
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ConversionChainTests.Run();
            LiberaFx.Tests.ConversionOpeningTests.Run(pictures.FirstOrDefault());
            LiberaFx.Tests.ConversionUpgradeTests.Run();
            LiberaFx.Tests.ConversionHistoryTests.Run(Path.Combine(AppContext.BaseDirectory, "Assets", "Samples"));
            return;
        }
        if (args is ["--math-precision"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.MathPrecisionTests.Run();
            return;
        }
        if (args is ["--ir-owners"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.IrOwnerTests.Run();
            return;
        }
        if (args is ["--ir-heads"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.IrHeadTests.Run();
            return;
        }
        if (args is ["--pyxis-text"] or ["--pyxis-text", "write"])
        {
            InitializeIsolatedUi();
            // Not on this thread, which is the user interface's: reading a project comes back to it.
            Task.Run(() => LiberaFx.Tests.PyxisTextTests.RunAsync(args.Length == 2)).GetAwaiter().GetResult();
            return;
        }
        if (args is ["--vela"] or ["--vela", "write"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.VelaTests.Run(args.Length == 2);
            return;
        }
        if (args is ["--vela-godot", var velaGodot, .. { Length: <= 1 } velaMode]) // "time": the timing with 1,000 to 1,000,000 particles
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.VelaValueTests.Run(velaGodot, velaMode.FirstOrDefault());
            return;
        }
        if (args is ["--gpu-fast-math"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuFastMathTests.Run();
            return;
        }
        if (args is ["--gpu-event-spawn"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuEventSpawnTests.Run();
            LiberaFx.Tests.GpuEventSpawnGroupTests.Run();
            return;
        }
        if (args is ["--fluid-spray"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.FluidSprayTests.Run();
            LiberaFx.Tests.WaterSprayTests.Run();
            return;
        }
        if (args is ["--gpu-point-set-sources"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GpuPointSetSourceTests.Run();
            return;
        }
        if (args is ["--point-set-fixtures", var pointSetDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PointSetGpuTests.WriteFixtures(pointSetDirectory);
            return;
        }
        // #210: the editor's asset pick end to end; with a directory it also leaves AssetPick.godot.lfxp there for
        // Godot's asset_pick_play_smoke.
        if (args is ["--asset-pick"] or ["--asset-pick", _])
        {
            InitializeIsolatedUi();
            var keep = args.Length == 2;
            var assetPickDirectory = keep ? args[1]
                : Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "asset-pick-" + Guid.NewGuid().ToString("N"));
            try { LiberaFx.Tests.AssetPickEndToEndTests.Run(assetPickDirectory); }
            finally { if (!keep) try { Directory.Delete(assetPickDirectory, true); } catch (IOException) { } }
            return;
        }
        if (args is ["--engine-renderers"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.EngineRendererTests.Run();
            return;
        }
        if (args is ["--engine-resources"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.EngineResourceTests.Run();
            return;
        }
        if (args is ["--finish-fixtures", var finishDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.FinishFixtures.Write(finishDirectory);
            return;
        }
        if (args is ["--finish"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.FinishTests.Run();
            return;
        }
        if (args is ["--scalability"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ScalabilityTests.Run();
            return;
        }
        if (args is ["--csharp-declarations"])
        {
            LiberaFx.Tests.CSharpDeclarationsTests.Run();
            return;
        }
        if (args is ["--limits"])
        {
            LiberaFx.Tests.StatisticsTests.Limits();
            return;
        }
        if (args is ["--statistics"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.StatisticsTests.Statistics();
            LiberaFx.Tests.CpuCostTests.Run(); // #271
            return;
        }
        if (args is ["--visibility-skip"])
        {
            LiberaFx.Tests.VisibilitySkipTests.Run();
            return;
        }
        if (args is ["--point-set-gpu"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PointSetGpuTests.Run();
            return;
        }
        if (args is ["--vertex-animation-card"] or ["--vertex-animation-card", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.VertexAnimationTests.RunCard(args.ElementAtOrDefault(1));
            return;
        }
        if (args is ["--vertex-animation"])
        {
            LiberaFx.Tests.VertexAnimationTests.Run(GodotPackagePreviewTests.FindRepositoryRoot());
            return;
        }
        if (args is ["--finished-textures"] or ["--finished-textures", _])
        {
            LiberaFx.Tests.FinishedAnimationTests.Run(args.ElementAtOrDefault(1));
            return;
        }
        if (args is ["--damaged-model-files"])
        {
            LiberaFx.Tests.DamagedModelFileTests.Run();
            return;
        }
        if (args is ["--gltf-file"])
        {
            LiberaFx.Tests.GltfFileTests.Run();
            return;
        }
        if (args is ["--point-files"] or ["--point-files", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PointFileTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--point-set-morph"])
        {
            InitializeIsolatedUi();
            PointSetMorphTests.Run();
            return;
        }
        if (args is ["--point-set-viewer"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PointSetViewerTests.Run();
            LiberaFx.Tests.PointSetMeshBasisTests.Run();
            return;
        }
        if (args is ["--shape-cards"] or ["--shape-cards", _])
        {
            InitializeIsolatedUi();
            if (args.Length > 1) _ = new LiberaFx.Services.Settings.ThemeSettingsService();
            LiberaFx.Tests.ShapeCardTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--text-points"] or ["--text-points", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.TextPointTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--text-default-fixture", var textNodeFile])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.TextPointTests.WriteDefault(textNodeFile);
            return;
        }
        if (args is ["--emit-shapes"] or ["--emit-shapes", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.EmitShapeTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--graph-layers"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GraphLayerTests.Run();
            return;
        }
        if (args is ["--shader-sdk-godot", var shaderGodot])
        {
            LiberaFx.Tests.ShaderSdkTests.RunGodot(shaderGodot);
            return;
        }
        if (args is ["--shader-sdk"])
        {
            LiberaFx.Tests.ShaderSdkTests.Run();
            return;
        }
        if (args is ["--world-fields"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.WorldFieldTests.Run();
            return;
        }
        if (args is ["--tags"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.LiberaTagTests.Run();
            LiberaFx.Tests.ViewSmokeTests.VerifyTagPickerView();
            return;
        }
        if (args is ["--particle-material-fixtures"])
        {
            // The checks of the materials write their graphs into LIBERAFX_PARTICLE_MATERIAL_FIXTURES.
            InitializeIsolatedUi();
            LiberaFx.Tests.ParticleMaterialTests.Run();
            return;
        }
        if (args is ["--cpu-particles"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CpuParticleCompilationTests.Run();
            LiberaFx.Tests.RibbonFieldTests.Run();
            return;
        }
        if (args is ["--emitter-input"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.EmitterInputTests.Run();
            return;
        }
        if (args is ["--particle-goal"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ParticleGoalTests.Run();
            return;
        }
        if (args is ["--constraints"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ConstraintTests.Run();
            return;
        }
        if (args is ["--constraint-fixtures", var constraintDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ConstraintTests.WriteFixtures(constraintDirectory);
            return;
        }
        if (args is ["--particle-goal-fixtures", var goalDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ParticleGoalTests.WriteFixtures(goalDirectory);
            return;
        }
        if (args is ["--cpu-particle-fixture", var directory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CpuParticleCompilationTests.WriteNativeFixture(directory);
            return;
        }
        if (args is ["--spawnable-hierarchy"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SpawnableHierarchyTests.Run();
            Console.WriteLine("Nested Spawnable and scoped CPU compilation checks passed.");
            return;
        }
        if (args is ["--spawnable-hierarchy-fixtures", var spawnableFixtureDirectory])
        {
            LiberaFx.Tests.SpawnableHierarchyTests.WriteFixtures(spawnableFixtureDirectory);
            return;
        }
        if (args is ["--spawnable-hierarchy-extra-fixtures", var extraFixtureDirectory])
        {
            LiberaFx.Tests.SpawnableHierarchyTests.WriteAdditionalFixtures(extraFixtureDirectory);
            return;
        }
        if (args is ["--scene-depth"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SceneDepthTests.Run();
            return;
        }
        if (args is ["--scene-depth-fixtures", var sceneDepthDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SceneDepthTests.WriteFixtures(sceneDepthDirectory);
            return;
        }
        if (args is ["--emitter-delta-fixtures", var emitterDeltaDirectory])
        {
            LiberaFx.Tests.EmitterDeltaFixtures.Write(emitterDeltaDirectory);
            return;
        }
        if (args is ["--shared-chandelier-fixtures", var sharedChandelierDirectory])
        {
            LiberaFx.Tests.SharedChandelierFixtures.Write(sharedChandelierDirectory);
            return;
        }
        if (args is ["--shared-chandelier"])
        {
            LiberaFx.Tests.SharedChandelierFixtures.Run();
            return;
        }
        if (args is ["--shared-chains-fixtures", var sharedChainsDirectory]) // #193
        {
            LiberaFx.Tests.SharedChainsFixtures.Write(sharedChainsDirectory);
            return;
        }
        if (args is ["--shared-chains"]) // #193
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SharedChainsTests.Run();
            return;
        }
        if (args is ["--moving-home-fixtures", var movingHomeDirectory])
        {
            LiberaFx.Tests.MovingHomeFixtures.Write(movingHomeDirectory);
            return;
        }
        if (args is ["--moving-home"])
        {
            LiberaFx.Tests.MovingHomeFixtures.Run();
            return;
        }
        if (args is ["--spawn-timing-fixtures", var spawnTimingDirectory])
        {
            LiberaFx.Tests.SpawnTimingFixtures.Write(spawnTimingDirectory);
            return;
        }
        if (args is ["--spread-births-fixtures", var spreadBirthsDirectory])
        {
            LiberaFx.Tests.SpreadBirthsFixtures.Write(spreadBirthsDirectory);
            return;
        }
        if (args is ["--particle-stay-fixtures", var particleStayDirectory])
        {
            LiberaFx.Tests.ParticleStayFixtures.Write(particleStayDirectory);
            return;
        }
        if (args is ["--particle-stay"])
        {
            LiberaFx.Tests.ParticleStayTests.Run();
            return;
        }
        if (args is ["--spread-births"])
        {
            LiberaFx.Tests.SpreadBirthsFixtures.Run();
            return;
        }
        if (args is ["--fixed-step-fixtures", var fixedStepDirectory])
        {
            LiberaFx.Tests.FixedStepFixtures.Write(fixedStepDirectory);
            return;
        }
        if (args is ["--fixed-step-gpu"])
        {
            LiberaFx.Tests.FixedStepFixtures.Run();
            return;
        }
        if (args is ["--particle-signal-timings"]) // by hand, under the lock "measure"
        {
            LiberaFx.Tests.ParticleSignalTests.Timings();
            return;
        }
        if (args is ["--spawn-timing"])
        {
            LiberaFx.Tests.SpawnTimingFixtures.Run();
            return;
        }
        if (args is ["--emitter-delta"])
        {
            LiberaFx.Tests.EmitterDeltaFixtures.Run();
            return;
        }
        if (args is ["--world-field-fixtures", var worldFieldDirectory])
        {
            LiberaFx.Tests.WorldFieldTests.WriteFixtures(worldFieldDirectory);
            return;
        }
        if (args is ["--ribbon"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.RibbonRendererCompilerTests.Run();
            return;
        }
        if (args is ["--quaternion-random"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.QuaternionRandomCompilationTests.Run();
            return;
        }
        if (args is ["--linked-standard-modules"])
        {
            InitializeIsolatedUi();
            LinkedStandardModuleTests.Run();
            return;
        }
        if (args is ["--effect-language"])
        {
            EffectExpressionTests.Run();
            EffectLanguageTests.Run();
            LiberaFx.Tests.ExpressionNodesTests.RunLanguage();
            return;
        }
        if (args is ["--code-text"])
        {
            LiberaFx.Tests.CodeTextTests.Run();
            return;
        }
        if (args is ["--expression-nodes"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ExpressionNodesTests.Run();
            return;
        }
        if (args is ["--project-text"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ProjectTextTests.Run();
            return;
        }
        if (args is ["--project-save"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.SaveBesideWindowTests.Run();
            return;
        }
        if (args is ["--effect-binary"])
        {
            InitializeIsolatedUi();
            EffectBinaryTests.Run();
            EffectBinaryConverterTests.Run();
            LiberaFx.Tests.PackageLoadCheckTests.Run();
            LiberaFx.Tests.GpuMemoryCheckTests.Run();
            ResourceIdentityConverterTests.Run();
            VmIrPassTests.Run();
            return;
        }
        if (args is ["--engine-parity"])
        {
            InitializeIsolatedUi();
            EngineParityAuditTests.Run();
            return;
        }
        if (args is ["--editor-appearance-audit", var outputDirectory])
        {
            InitializeIsolatedUi();
            EditorAppearanceAudit.Capture(outputDirectory);
            return;
        }
        if (args is ["--source-batch-contracts"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GameIoCompilationTests.Run();
            PreviewDebugDrawTests.Run();
            GraphRevisionDiffTests.Run();
            PreviewAcknowledgementTests.Run();
            DocumentationCaptureTests.Run();
            return;
        }
        if (args is ["--preview-debug"] or ["--preview-debug", _])
        {
            InitializeIsolatedUi();
            PreviewDebugDrawTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--graph-ux"])
        {
            InitializeIsolatedUi();
            GraphUxTests.Run();
            GraphCardLayerTests.Run();
            GraphRerouteTests.Run();
            LiberaFx.Tests.ViewSmokeTests.VerifyOutlinerView();
            LiberaFx.Tests.ViewSmokeTests.VerifyHistoryView();
            return;
        }
        if (args is ["--recovery"]) { InitializeIsolatedUi(); RecoveryTests.Run(); return; }
        if (args is ["--recovery-child", var recoveryRoot, var recoveryMode, var recoveryProject])
        { InitializeIsolatedUi(); RecoveryTests.RunChild(recoveryRoot, recoveryMode, recoveryProject); return; }
        if (args is ["--first-steps"]) { InitializeIsolatedUi(); FirstStepsTests.Run(); return; }
        if (args is ["--language-switch"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.LanguageSwitchTests.Run();
            return;
        }
        if (args is ["--graph-cards"])
        {
            InitializeIsolatedUi();
            GraphCardLayerTests.Run();
            CardCornersTests.Run();
            return;
        }
        if (args is ["--editor-spacing", ..])
        {
            InitializeIsolatedUi();
            if (args.Length == 2) LiberaFx.Tests.EditorSpacingTests.Pictures(args[1]);
            else LiberaFx.Tests.EditorSpacingTests.Run();
            return;
        }
        if (args is ["--effect-card"])
        {
            InitializeIsolatedUi();
            EffectCardTests.Run();
            return;
        }
        if (args is ["--folded-inputs"])
        {
            InitializeIsolatedUi();
            FoldedInputsTests.Run();
            return;
        }
        if (args is ["--graph-reroute"])
        {
            InitializeIsolatedUi();
            GraphRerouteTests.Run();
            return;
        }
        if (args is ["--authoring-batch"])
        {
            InitializeIsolatedUi();
            GraphFlowLayoutTests.Run();
            AppUpdateServiceTests.Run();
            ChatGraphReferenceTests.Run();
            return;
        }
        if (args is ["--operator-skill"])
        {
            InitializeIsolatedUi();
            OperatorSkillTests.Run();
            GraphFlowLayoutTests.Run();
            AppUpdateServiceTests.Run();
            ChatGraphReferenceTests.Run();
            return;
        }
        if (args is ["--mcp-tool-contract"])
        {
            InitializeIsolatedUi();
            McpToolContractTests.Run();
            return;
        }
        if (args is ["--mcp-project-files"])
        {
            InitializeIsolatedUi();
            ProjectFileMcpTests.Run();
            return;
        }
        if (args is ["--material-authoring"])
        {
            InitializeIsolatedUi();
            MaterialAuthoringTests.Run();
            AssetAuthoringTests.Run();
            LiberaFx.Tests.AssetReferenceTests.Run();
            return;
        }
        if (args is ["--model-draw", var modelFixtureDirectory])
        {
            InitializeIsolatedUi();
            ModelDrawTests.Run(modelFixtureDirectory);
            return;
        }
        if (args is ["--real-rhi-fixtures", var realRhiFixtureDirectory])
        {
            InitializeIsolatedUi();
            RealRhiFixtures.Run(realRhiFixtureDirectory);
            return;
        }
        if (args is ["--model-material-animation", var materialFixtureDirectory])
        {
            InitializeIsolatedUi();
            ModelDrawTests.Run(materialFixtureDirectory, materialAnimation: true);
            return;
        }
        if (args is ["--authored-quality", var qualityFixtureDirectory])
        {
            InitializeIsolatedUi();
            AuthoredQualityTests.Run(qualityFixtureDirectory);
            return;
        }
        if (args is ["--lifecycle-authoring-ui"])
        {
            InitializeIsolatedUi();
            LifecycleAuthoringInterfaceTests.Run();
            return;
        }
        if (args is ["--live-game-asset-override", var assetOverrideRoot])
        {
            // #141: needs a fresh liberafx_native (LIBERAFX_NATIVE_TEST_LIBRARY or LIBERAFX_PREVIEW_NATIVE_LIBRARY).
            InitializeIsolatedUi();
            RunOnUiThread(LiveGameAssetOverrideTests.RunAsync(assetOverrideRoot), TimeSpan.FromSeconds(90),
                "Live game asset override checks timed out.");
            return;
        }
        if (args is ["--live-game-editor-ui", var liveEditorRoot])
        {
            // The Live Game window against an isolated loopback spool (no engine, no native library).
            InitializeIsolatedUi();
            RunOnUiThread(LiveGameEditorUiTests.RunAsync(liveEditorRoot), TimeSpan.FromSeconds(45),
                "Live game editor UI checks timed out.");
            return;
        }
        if (args is ["--live-game-fixtures", var liveFixtureDirectory])
        {
            InitializeIsolatedUi();
            LiveGameSessionFixtures.Run(liveFixtureDirectory);
            return;
        }
        if (args is ["--authored-lifecycle", var lifecycleFixtureDirectory])
        {
            InitializeIsolatedUi();
            AuthoredLifecycleTests.Run(lifecycleFixtureDirectory);
            return;
        }
        if (args is ["--inline-groups-ui"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Use an isolated absolute data root.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            InlineGroupInterfaceTests.Run();
            return;
        }
        if (args is ["--hidden-graphs"])
        {
            InitializeIsolatedUi();
            HiddenGraphTests.Run();
            return;
        }
        if (args is ["--debugger-fixtures", var debuggerFixtureDirectory])
        {
            InitializeIsolatedUi();
            ExecutionDebuggerFixtures.Write(debuggerFixtureDirectory);
            return;
        }
        if (args is ["--int32"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.Int32CompilationTests.Run();
            LiberaFx.Tests.BoolCompilationTests.Run();
            return;
        }
        if (args is ["--inline-groups"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Use an isolated absolute data root.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            InlineGroupTests.Run();
            return;
        }
        if (args is ["--viewer-discovery-engine", .. var viewerPids])
        {
            var processIds = viewerPids.Select(pid => int.TryParse(pid, out var parsed) ? parsed : 0).ToArray();
            if (processIds.Length is < 1 or > 2 || processIds.Any(id => id <= 0) ||
                processIds.Distinct().Count() != processIds.Length)
                throw new ArgumentException("Pass one or two distinct dedicated Unreal Viewer PIDs.");
            InitializeIsolatedUi();
            ViewerDiscoveryEngineTests.Run(processIds);
            return;
        }
        if (args is ["--resource-identity"])
        {
            InitializeIsolatedUi();
            ResourceIdentityTests.Run();
            ResourceIdentityExportTests.Run();
            ResourceIdentityConverterTests.Run();
            ResourceIdentityProjectHistoryTests.Run();
            ResourceIdentityScopedPackageTests.Run();
            return;
        }
        if (args is ["--viewer-discovery"])
        {
            InitializeIsolatedUi();
            RunOnUiThread(ViewerDiscoveryTests.RunAsync(), TimeSpan.FromSeconds(45), "Viewer discovery checks timed out.");
            return;
        }
        // #426: one English name has one Japanese name, and English finds it.
        if (args is ["--translation-words"])
        {
            InitializeIsolatedUi();
            TranslationWordTests.Run();
            return;
        }
        if (args is ["--anything-search"])
        {
            InitializeIsolatedUi();
            AnythingSearchTests.Run();
            return;
        }
        if (args is ["--extension-host", var sampleDirectory])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root) || !Path.IsPathFullyQualified(sampleDirectory))
                throw new ArgumentException("Use isolated absolute data/sample paths.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            ExtensionHostTests.Run(sampleDirectory);
            return;
        }
        if (args is ["--graph-revision-diff"])
        {
            InitializeIsolatedUi();
            GraphRevisionDiffTests.Run();
            return;
        }
        if (args is ["--graph-file-comparison"])
        {
            InitializeIsolatedUi();
            GraphRevisionDiffTests.VerifyFileComparison();
            return;
        }
        if (args is ["--vcs-workspace"])
        {
            InitializeIsolatedUi();
            ExtensionHostTests.VerifyBundledVcs();
            return;
        }
        if (args is ["--crash-reports"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Use an isolated absolute data root.");
            CrashReport48SourceTests.RunAsync().GetAwaiter().GetResult();
            return;
        }
        if (args is ["--crash-report-extension", var crashProviderDirectory])
        {
            InitializeIsolatedUi();
            ExtensionHostTests.VerifyCrashProvider(crashProviderDirectory);
            return;
        }
        if (args is ["--chat-adapters"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Use an isolated absolute data root.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            var task = ChatSourceTests.RunAsync();
            var frame = new Avalonia.Threading.DispatcherFrame();
            var timedOut = false;
            using var timeout = Avalonia.Threading.DispatcherTimer.RunOnce(() =>
            {
                timedOut = true;
                frame.Continue = false;
            }, TimeSpan.FromSeconds(60));
            _ = task.ContinueWith(_ => Avalonia.Threading.Dispatcher.UIThread.Post(() => frame.Continue = false),
                TaskScheduler.Default);
            if (!task.IsCompleted) Avalonia.Threading.Dispatcher.UIThread.PushFrame(frame);
            if (timedOut) throw new TimeoutException("Chat source checks timed out.");
            task.GetAwaiter().GetResult();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--logical-signals")
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root) ||
                args.Length == 2 && !Path.IsPathFullyQualified(args[1]))
                throw new ArgumentException("Use isolated absolute data/fixture paths for logical Signal checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            LiberaFx.Tests.LogicalSignalTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--runtime-enum-branches")
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root) ||
                args.Length == 2 && !Path.IsPathFullyQualified(args[1]))
                throw new ArgumentException("Use isolated absolute data/fixture paths for runtime Enum checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            LiberaFx.Tests.RuntimeEnumBranchTests.Run(args.Length == 2 ? args[1] : null);
            LiberaFx.Tests.EnumCatalogTests.Run();
            return;
        }
        if (args is ["--standard-modules-ui", var moduleReviewDirectory])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root) || !Path.IsPathFullyQualified(moduleReviewDirectory))
                throw new ArgumentException("Use isolated absolute data/review paths for module UI checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            StandardModuleInterfaceTests.Run(moduleReviewDirectory);
            return;
        }
        if (args is ["--collide-shapes"])
        {
            InitializeIsolatedUi();
            CollideShapeTests.Run();
            Console.WriteLine("Collide shape tests passed.");
            return;
        }
        if (args is ["--host-read-outputs"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.HostReadOutputTests.Run();
            Console.WriteLine("Host-read output tests passed.");
            return;
        }
        if (args is ["--initial-value"])
        {
            InitializeIsolatedUi();
            InitialValueTests.Run();
            return;
        }
        if (args is ["--common-modules"])
        {
            InitializeIsolatedUi();
            CommonModuleTests.Run();
            Console.WriteLine("Common module tests passed.");
            return;
        }
        if (args is ["--noise-nodes"])
        {
            InitializeIsolatedUi();
            NoiseNodeTests.Run();
            Console.WriteLine("Noise node tests passed.");
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--standard-modules")
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root) ||
                args.Length == 2 && !Path.IsPathFullyQualified(args[1]))
                throw new ArgumentException("Use isolated absolute data/fixture paths for standard-module checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            StandardModuleTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--billboard-groups")
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root) ||
                args.Length == 2 && !Path.IsPathFullyQualified(args[1]))
                throw new ArgumentException("Use isolated absolute data/fixture paths for Billboard checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            BillboardGroupTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--asset-references"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Set an absolute isolated LIBERAFX_DATA_ROOT for asset-reference checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            LiberaFx.Tests.AssetReferenceTests.Run();
            LiberaFx.Tests.ResourceWorkspaceTests.Run();
            AssetAuthoringTests.Run();
            AssetSceneProtocolTests.Run();
            return;
        }
        // #221; with a folder it also saves pictures of both windows there.
        if (args is ["--resource-lists"] or ["--resource-lists", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ResourceListTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--resource-workspace"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Set an absolute isolated LIBERAFX_DATA_ROOT for resource workspace checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            LiberaFx.Tests.ResourceWorkspaceTests.Run();
            AssetAuthoringTests.Run();
            AssetSceneProtocolTests.Run();
            return;
        }
        if (args is ["--conversion-registry"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Set an absolute isolated LIBERAFX_DATA_ROOT for conversion registry checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            LiberaFx.Tests.GraphTypeDiagnosticsTests.Run();
            Console.WriteLine("Explicit conversion registry, type diagnostics, catalog and compilation checks passed.");
            return;
        }
        if (args.Length == 1 && args[0] == "--curve-lut")
        {
            // #270: the F-Curve table checks and the Timeline's curve compilation (table and exact keys).
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            CurveLutTests.Run();
            TimelineTests.Run();
            return;
        }
        if (args is ["--signal-timeline-fixtures", var timelineFixtures])
        {
            InitializeIsolatedUi();
            SignalTimelineTests.WriteFixtures(timelineFixtures);
            return;
        }
        if (args is ["--signal-timeline"])
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrEmpty(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Use an isolated absolute data path for Signal timeline verification.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            TimelineTests.Run();
            PlaybackLoopTests.Run();
            SignalTimelineTests.Run();
            LiberaFx.Tests.ViewSmokeTests.VerifyTimelineViews();
            PreviewSignalSendTests.Run();
            return;
        }
        if (args is ["--inspector-plugins"] or ["--inspector-plugins-reload"] or
            ["--inspector-plugins-tampered-check"] or ["--inspector-plugins-disabled-check"] or
            ["--inspector-plugins-missing-check"])
        {
            var inspectorDataRoot = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrWhiteSpace(inspectorDataRoot) || !Path.IsPathFullyQualified(inspectorDataRoot))
                throw new ArgumentException("Set an absolute isolated LIBERAFX_DATA_ROOT for inspector SDK regressions.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            if (args[0] == "--inspector-plugins") LiberaFx.Tests.InspectorPluginTests.Run();
            else if (args[0] == "--inspector-plugins-reload") LiberaFx.Tests.InspectorPluginTests.RunReloadChild();
            else if (args[0] == "--inspector-plugins-tampered-check") LiberaFx.Tests.InspectorPluginTests.RunTamperedChildCheck();
            else if (args[0] == "--inspector-plugins-missing-check") LiberaFx.Tests.InspectorPluginTests.RunMissingChildCheck();
            else LiberaFx.Tests.InspectorPluginTests.RunDisabledChildCheck();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--sequence")
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT");
            if (string.IsNullOrEmpty(root) || !Path.IsPathFullyQualified(root))
                throw new ArgumentException("Set an absolute isolated LIBERAFX_DATA_ROOT for Sequence verification.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            if (args.Length == 2 && !Path.IsPathFullyQualified(args[1]))
                throw new ArgumentException("Use an absolute Sequence fixture output directory.");
            SequenceNodeTests.Run(args.Length == 2 ? args[1] : null);
            Console.WriteLine("Sequence dynamic pins, Signal cardinality, persistence, history, MCP and native execution passed.");
            return;
        }
        if (args is ["--group-exposed-schema"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for group exposed metadata regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            GroupExposedSchemaTests.Run();
            GroupExposedInterfaceTests.Run();
            Console.WriteLine("Group exposed metadata persistence, cloning and history checks passed.");
            return;
        }
        if (args is ["--custom-node-compilation"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for custom compiler regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            LiberaFx.Tests.CustomNodeCompilationTests.Run();
            Console.WriteLine("Custom node compilation regression passed (no windows).");
            return;
        }
        if (args is ["--preview-range"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the preview range regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            PreviewRangeTests.Run();
            return;
        }
        if (args is ["--list-rows"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the list row regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            ListRowTests.Run();
            return;
        }
        if (args is ["--transform-inputs"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the Transform input regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            TransformInputTests.Run();
            return;
        }
        if (args is ["--parameter-rows"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the parameter row regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            ParameterRowTests.Run();
            return;
        }
        if (args is ["--formula-many"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.FormulaManyTests.Run();
            return;
        }
        if (args is ["--code-node"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CodeNodeTests.Run();
            return;
        }
        if (args is ["--formula-fields"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.FormulaFieldTests.Run();
            return;
        }
        if (args is ["--color-schemes"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the color scheme regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            ColorSchemeTests.Run();
            return;
        }
        if (args is ["--input-height"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the input height regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            InputHeightTests.Run();
            return;
        }
        if (args is ["--preview-motion"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the preview motion regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            PreviewMotionTests.Run();
            return;
        }
        if (args is ["--preview-range-lengths"])
        {
            PreviewRangeTests.ListSampleLengths();
            return;
        }
        if (args is ["--effect-node-fixtures", var effectNodeDirectory])
        {
            InitializeIsolatedUi();
            EffectNodeTests.WriteFixtures(effectNodeDirectory);
            return;
        }
        if (args is ["--preview-report"])
        {
            InitializeIsolatedUi();
            PreviewReportTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--preview-report-views"] or ["--preview-report-views", _])
        {
            InitializeIsolatedUi();
            PreviewReportViewTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--instance-limits"])
        {
            InitializeIsolatedUi();
            InstanceLimitTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--scope-fixtures"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ScopeFixtureTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--language-windows"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.LanguageWindowsTests.Run();
            return;
        }
        if (args is ["--curve-uniform-hints"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CurveUniformHintTests.Run();
            return;
        }
        if (args is ["--text-capacity-hints"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.TextCapacityHintTests.Run();
            return;
        }
        if (args is ["--emitter-matrix-hints"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.EmitterMatrixHintTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--root-delay"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.RootDelayTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--wait-for-signal"])
        {
            InitializeIsolatedUi();
            WaitForSignalTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--inner-particle-signal"])
        {
            InitializeIsolatedUi();
            InnerParticleSignalTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--inner-on-destroy"])
        {
            InitializeIsolatedUi();
            InnerOnDestroyTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--effect-node-plays"])
        {
            InitializeIsolatedUi();
            EffectNodePlayTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--effect-node-ends"])
        {
            InitializeIsolatedUi();
            EffectNodeEndTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--effect-node"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the Effect node regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            EffectNodeTests.Run();
            LiberaFx.Tests.ScopeFixtureTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            EffectNodeEndTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--instance-matrix-ui"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.InstanceMatrixUiTests.Run();
            return;
        }
        if (args is ["--instance-matrix"])
        {
            LiberaFx.Tests.InstanceMatrixTests.Run();
            return;
        }
        if (args is ["--package-cost-weight"])
        {
            LiberaFx.Tests.PackageCostWeightTests.Run();
            return;
        }
        if (args is ["--warmup"])
        {
            LiberaFx.Tests.WarmupTests.Run(LiberaFx.Services.Preview.PreviewNativeLibrary.ResolveLibraryPath());
            return;
        }
        if (args is ["--seed"])
        {
            InitializeIsolatedUi();
            SeedTests.Run();
            return;
        }
        if (args is ["--fixed-step"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the fixed step regression.");
            FixedStepTests.Run();
            return;
        }
        if (args is ["--time-contract"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the time contract regression.");
            TimeContractTests.Run();
            return;
        }
        // #117 stage 4 (docs/design/past-assets.md): frozen past assets against their recorded summaries.
        if (args is ["--past-assets", ..] or ["--past-assets-update", ..] && args.Length <= 2)
        {
            InitializeIsolatedUi();
            PastAssetTests.Run(args.Length == 2 ? args[1] : null, update: args[0] == "--past-assets-update");
            return;
        }
        if (args is ["--past-assets-freeze", var pastAssetFolder, var pastAssetSamples, var pastAssetCommit, .. var pastAssetName] && pastAssetName.Length <= 1)
        {
            InitializeIsolatedUi();
            LiberaFx.Models.Graph.SharedPointNames.Current = LiberaFx.Services.Samples.ParticleSamples.AllSharedNames;
            PastAssetFreeze.Run(pastAssetFolder, pastAssetSamples, pastAssetCommit, pastAssetName.FirstOrDefault());
            return;
        }
        if (args is ["--post-process-fixtures", var postProcessDirectory])
        {
            InitializeIsolatedUi(); // for the projects that it saves
            LiberaFx.Tests.PostProcessTests.WriteFixtures(postProcessDirectory);
            return;
        }
        if (args is ["--draw-order"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.DrawOrderTests.Run();
            return;
        }
        if (args is ["--game-tags"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.GameTagEditorTests.Run();
            return;
        }
        if (args is ["--budget"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.BudgetTests.Run();
            return;
        }
        if (args is ["--quality-stop"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.QualityLodTests.RunNative();
            return;
        }
        if (args is ["--quality-lod"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.QualityLodTests.Run();
            return;
        }
        if (args is ["--gpu-live-timing-fixtures", var gpuLiveDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.DrawOrderTests.WriteGpuLiveTimingFixtures(gpuLiveDirectory);
            return;
        }
        if (args is ["--draw-order-fixtures", var drawOrderDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.DrawOrderTests.WriteFixtures(drawOrderDirectory);
            return;
        }
        if (args is ["--units-fixtures", var unitsDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.WorldFieldTests.WriteUnitsFixture(unitsDirectory);
            return;
        }
        // #164 engine content: an effect attached to a bone, and particles riding an Engine Spline.
        if (args is ["--engine-content"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.WorldFieldTests.CheckAttachFixture();
            PointSetCompilationTests.CheckEngineSplineFollow();
            Console.WriteLine("Engine content fixtures passed.");
            return;
        }
        if (args is ["--engine-content-fixtures", var engineContentDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.WorldFieldTests.WriteAttachFixture(engineContentDirectory);
            PointSetCompilationTests.WriteEngineSplineFollowFixture(engineContentDirectory);
            Console.WriteLine("Engine content fixtures written to " + engineContentDirectory);
            return;
        }
        if (args is ["--bounds-fixtures", var boundsDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.BoundsTests.WriteFixtures(boundsDirectory);
            return;
        }
        if (args is ["--checked-in-gpu-programs"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CheckedInGpuProgramTests.Run();
            return;
        }
        if (args is ["--gpu-program-export"])
        {
            InitializeIsolatedUi();
            GpuProgramExportTests.Run();
            return;
        }
        if (args is ["--camera-weather"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.CameraWeatherTests.Run();
            return;
        }
        if (args is ["--particle-sort"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ParticleSortTests.Run();
            return;
        }
        if (args is ["--bounds"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.BoundsTests.Run();
            return;
        }
        if (args is ["--render-targets"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.RenderTargetTests.Run();
            return;
        }
        if (args is ["--number-drag"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.NumberDragTests.Run();
            return;
        }
        if (args is ["--not-drawn-cost"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.NotDrawnTests.Cost();
            return;
        }
        if (args is ["--quality-view"] or ["--quality-view", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.QualityViewTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--not-drawn"] or ["--not-drawn", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.NotDrawnTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--package-needs"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PackageNeedsTests.Run();
            return;
        }
        if (args is ["--target-renderers"] or ["--target-renderers", _])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.TargetRendererTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--project-settings"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.ProjectSettingsTests.Run();
            return;
        }
        if (args is ["--render-target-fixtures", var renderTargetDirectory])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.RenderTargetTests.WriteFixtures(renderTargetDirectory);
            return;
        }
        if (args is ["--post-process"])
        {
            InitializeIsolatedUi();
            LiberaFx.Tests.PostProcessTests.Run();
            return;
        }
        if (args is ["--format-versions"])
        {
            FormatVersionContractTests.Run();
            return;
        }
        if (args is ["--shared-libraries"])
        {
            SharedLibraryTests.Run();
            // The Point Set library editor flow needs the UI (only with an isolated data root).
            if (Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { Length: > 0 }) InitializeIsolatedUi();
            PointSetLibraryTests.Run();
            return;
        }
        if (args is ["--dependency-graph"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the dependency graph regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            DependencyGraphTests.Run();
            return;
        }
        if (args is ["--missing-assets"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the missing asset regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            MissingAssetTests.Run();
            return;
        }
        if (args is ["--project-archive"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the project archive checks.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            ProjectArchiveTests.Run();
            return;
        }
        if (args is ["--node-packs"] or ["--node-packs", _])
        {
            InitializeIsolatedUi();
            NodePackTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--unknown-nodes"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for the unknown node regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            UnknownNodeTests.Run();
            return;
        }
        if (args is ["--game-io"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for Game I/O regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            LiberaFx.Tests.GameIoCompilationTests.Run();
            PreviewAcknowledgementTests.Run();
            DocumentationCaptureTests.Run();
            Console.WriteLine("Game I/O graph, metadata, signal lowering and package regressions passed.");
            return;
        }
        if (args is ["--compiled-preview-protocol"])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set isolated LIBERAFX_DATA_ROOT for preview transport regression.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            CompiledPreviewProtocolTests.Run();
            Console.WriteLine("Compiled preview protocol regression passed (no windows).");
            return;
        }
        if (args is ["--fireworks-save-sample", var fireworksSamplePath])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")) ||
                !Path.IsPathFullyQualified(fireworksSamplePath))
                throw new ArgumentException("Use isolated LIBERAFX_DATA_ROOT and an absolute sample output path.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            using var memory = new MemoryStream();
            byte[]? previousPackage = null;
            if (File.Exists(fireworksSamplePath))
            {
                using var existing = new MemoryStream(File.ReadAllBytes(fireworksSamplePath));
                var project = new LiberaFx.Services.Project.ProjectFileService().LoadAsync(existing).GetAwaiter().GetResult();
                if (!project.Graph.Nodes.Any(node => node.Kind == GraphNodeKind.SpawnableGroup && node.Name == "Launch") ||
                    !project.Graph.Nodes.Any(node => node.Kind == GraphNodeKind.SpawnableGroup && node.Name == "Burst"))
                    throw new InvalidOperationException("Refusing to overwrite an unrelated project with Fireworks instructions.");
                previousPackage = System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(
                    LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(project.Graph));
                var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
                workspace.InitializeFromSnapshot(project.Graph);
                if (project.History is not null) workspace.History.LoadSnapshot(project.History);
                var comment = workspace.Nodes.FirstOrDefault(node => node.Definition.Kind == GraphNodeKind.Comment &&
                    node.Name == LiberaFx.Services.Samples.FireworksSample.PreviewSetupTitle)
                    ?? workspace.CreateNode(GraphNodeKind.Comment, 0, 220);
                workspace.RenameNode(comment, LiberaFx.Services.Samples.FireworksSample.PreviewSetupTitle);
                workspace.SetParameter(comment, "text", System.Text.Json.JsonSerializer.SerializeToElement(LiberaFx.Services.Samples.FireworksSample.PreviewSetupText));
                workspace.SetParameter(comment, "width", System.Text.Json.JsonSerializer.SerializeToElement(LiberaFx.Services.Samples.FireworksSample.PreviewSetupWidth));
                workspace.SetParameter(comment, "height", System.Text.Json.JsonSerializer.SerializeToElement(LiberaFx.Services.Samples.FireworksSample.PreviewSetupHeight));
                workspace.MoveNodes(workspace.Nodes.Where(node => LiberaFx.Services.Samples.FireworksSample.RootPosition(node.Name) is not null)
                    .Select(node =>
                    {
                        var position = LiberaFx.Services.Samples.FireworksSample.RootPosition(node.Name)!.Value;
                        return (node, position.X, position.Y);
                    }));
                new LiberaFx.Services.Project.ProjectFileService().SaveAsync(memory, workspace).GetAwaiter().GetResult();
            }
            else LiberaFx.Services.Samples.FireworksSample.SaveAsync(memory).GetAwaiter().GetResult();
            File.WriteAllBytes(fireworksSamplePath, memory.ToArray());
            memory.Position = 0;
            var saved = new LiberaFx.Services.Project.ProjectFileService().LoadAsync(memory).GetAwaiter().GetResult();
            if (saved.History is null) throw new InvalidOperationException("Fireworks sample lacks project history.");
            if (previousPackage is not null && !previousPackage.AsSpan().SequenceEqual(
                System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(saved.Graph))))
                throw new InvalidOperationException("Layout update changed compiled Fireworks IDs, values or lifecycle metadata.");
            foreach (var node in saved.Graph.Nodes)
                if (LiberaFx.Services.Samples.FireworksSample.RootPosition(node.Name) is { } placement &&
                    (node.X != placement.X || node.Y != placement.Y))
                    throw new InvalidOperationException("Saved Fireworks root layout does not match the compact factory layout.");
            Console.WriteLine("History-bearing Fireworks sample saved with End=240 instructions (existing node UUIDs preserved): " + fireworksSamplePath);
            return;
        }
        if (args is ["--spawnable-adapter-fixtures", var adapterFixturePath])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")) ||
                !Path.IsPathFullyQualified(adapterFixturePath))
                throw new ArgumentException("Use an isolated LIBERAFX_DATA_ROOT and an absolute fixture path.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            SpawnableAdapterFixtureTests.Run(adapterFixturePath);
            return;
        }
        if (args is ["--godot-breakpoint", var godotExecutable, var godotProject])
        {
            InitializeIsolatedUi(); // the graph view model reads the editor localisation
            // Avalonia owns this thread's synchronisation context: pump it while the debugger session runs.
            RunOnUiThread(GodotBreakpointTests.Run(godotExecutable, godotProject), TimeSpan.FromSeconds(60),
                "The Godot breakpoint check did not finish within 60 s.");
            return;
        }
        if (args is ["--godot-editor-preview", var editorExecutable, var editorExtensionDll])
        {
            InitializeIsolatedUi();
            GodotEditorPreviewTests.Run(editorExecutable, editorExtensionDll);
            return;
        }
        if (args is ["--godot-package-preview", var previewExecutable, var extensionDll])
        {
            InitializeIsolatedUi();
            GodotPackagePreviewTests.RunActualGodot(previewExecutable, extensionDll);
            return;
        }
        if (args is ["--godot-package-preview"])
        {
            InitializeIsolatedUi();
            GodotPackagePreviewTests.Run();
            return;
        }
        if (args is ["--spawnable-package-binary", var binaryPackagePath])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")) ||
                !Path.IsPathFullyQualified(binaryPackagePath))
                throw new ArgumentException("Use an isolated LIBERAFX_DATA_ROOT and an absolute package output path.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            SpawnablePackageBinaryTests.Run(binaryPackagePath);
            return;
        }
        if (args is ["--fireworks-fixtures", var fireworksFixtureOutput])
        {
            InitializeIsolatedUi();
            FireworksLifecycleTests.Run(fireworksFixtureOutput, fixturesOnly: true);
            return;
        }
        if (args is ["--fireworks-lifecycle", var fireworksOutput])
        {
            if (string.IsNullOrEmpty(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")))
                throw new ArgumentException("Set an isolated absolute LIBERAFX_DATA_ROOT for Fireworks verification.");
            AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
            FireworksLifecycleTests.Run(fireworksOutput);
            return;
        }
        var dataRoot = args.Length > 0 && args[0] == "--solar-system" ||
            args is ["--window-layout"] or ["--gpu-editor"] or ["--runtime-integration"] or ["--spawnable-group"] or ["--graph-type-diagnostics"]
            ? Path.Combine(Environment.CurrentDirectory, "build", "window-layout-data-" + Guid.NewGuid().ToString("N"))
            : Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") is { } isolated && Path.IsPathFullyQualified(isolated)
                ? isolated : Path.GetTempPath(), "liberafx-comment-test-" + Guid.NewGuid().ToString("N"));
        Environment.SetEnvironmentVariable("LIBERAFX_DATA_ROOT", dataRoot);
        try { Run(args); }
        finally
        {
            CompleteTestApplication();
            if (Directory.Exists(dataRoot)) Directory.Delete(dataRoot, recursive: true);
        }
    }

    private static void RunDocumentationCapture(string? directory, Action<string> capture)
    {
        string? temporaryDirectory = null;
        var targetDirectory = directory ?? (temporaryDirectory = Path.Combine(
            Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT") ?? Path.GetTempPath(),
            "liberafx-docs-" + Guid.NewGuid().ToString("N")));
        try
        {
            InitializeIsolatedUi();
            capture(targetDirectory);
        }
        finally
        {
            if (temporaryDirectory is not null && Directory.Exists(temporaryDirectory))
                Directory.Delete(temporaryDirectory, recursive: true);
        }
    }

    private static void RunStartupLanguageModes()
    {
        var processPath = Environment.ProcessPath
            ?? throw new InvalidOperationException("Cannot locate test runner executable.");
        var needsAssemblyArg = string.Equals(
            Path.GetFileNameWithoutExtension(processPath),
            "dotnet",
            StringComparison.OrdinalIgnoreCase);
        string[] modes = ["ja", "invalid", "unsupported", "save-failure"];
        foreach (var mode in modes)
        {
            var startInfo = new System.Diagnostics.ProcessStartInfo(processPath)
            {
                UseShellExecute = false
            };
            if (needsAssemblyArg)
                startInfo.ArgumentList.Add(typeof(Program).Assembly.Location);
            startInfo.ArgumentList.Add("--language-startup");
            startInfo.ArgumentList.Add(mode);
            using var process = System.Diagnostics.Process.Start(startInfo)
                ?? throw new InvalidOperationException($"Failed to start --language-startup {mode}.");
            process.WaitForExit();
            if (process.ExitCode != 0)
                throw new InvalidOperationException(
                    $"--language-startup {mode} failed with exit code {process.ExitCode}.");
        }
    }

    private static void Run(string[] args)
    {
        string? languageFixture = null;
        if (args is ["--language-startup", var mode])
        {
            languageFixture = mode switch
            {
                "ja" => """{"Language":"ja"}""",
                "invalid" => "{invalid",
                "unsupported" => """{"Language":"unsupported"}""",
                "save-failure" => "",
                _ => throw new ArgumentException("Unknown language startup fixture.")
            };
            var directory = Path.Combine(LiberaFx.Services.Settings.AppDataDirectory.Root, "LiberaFx");
            Directory.CreateDirectory(directory);
            if (mode == "save-failure") Directory.CreateDirectory(Path.Combine(directory, "language.json"));
            else File.WriteAllText(Path.Combine(directory, "language.json"), languageFixture);
        }
        AppBuilder.Configure<App>().UsePlatformDetect().SetupWithoutStarting();
        if (args is ["--field-ui-review", var fieldReviewDirectory])
        {
            FieldInterfaceTests.Run(fieldReviewDirectory);
            Console.WriteLine("Field settings UI: named choices, disabled settings, undo and Japanese labels passed.");
            return;
        }
        if (args is ["--matrix-ui-review", var reviewDirectory])
        {
            MatrixInterfaceTests.Run(reviewDirectory);
            Console.WriteLine("Actual Matrix pin click, undo/redo and localized inspector UI checks passed.");
            return;
        }
        if (args.Length == 1 && args[0] == "--picture-types")
        {
            PictureTypesTests.Run();
            return;
        }
        if (args.Length == 1 && args[0] == "--remap")
        {
            RemapTests.Run();
            return;
        }
        if (args.Length == 1 && args[0] == "--value-logic")
        {
            ValueLogicTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--select-node")
        {
            if (args.Length == 2) SelectNodeTests.Capture(args[1]); else SelectNodeTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--kernel-groups")
        {
            if (args.Length == 2) GpuKernelGroupTests.Capture(args[1]); else GpuKernelGroupTests.Run();
            return;
        }
        if (args.Length is 2 or 3 && args[0] == "--stage-trial-fixtures")
        {
            LiberaFx.Tests.StageTrialTests.WriteFixtures(args[1], args.Length == 3 ? args[2] : null);
            return;
        }
        if (args.Length is 2 or 3 && args[0] == "--runs-on-fixtures")
        {
            LiberaFx.Tests.RunsOnTests.WriteFixtures(args[1], args.Length == 3 ? args[2] : null);
            return;
        }
        if (args is ["--runs-on-editor"])
        {
            LiberaFx.Tests.RunsOnEditorTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--runs-on")
        {
            LiberaFx.Tests.RunsOnTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--stage-trial")
        {
            LiberaFx.Tests.StageTrialTests.Run(args.Length == 2 ? args[1] : null);
            return;
        }
        if (args is ["--wave"])
        {
            WaveGroupTests.Run();
            return;
        }
        if (args is ["--boundary-types"])
        {
            BoundaryTypeTests.Run();
            return;
        }
        if (args is ["--group-places"])
        {
            GroupPlacesTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--group-inputs")
        {
            if (args.Length == 2) GroupInputDefaultTests.Capture(args[1]); else GroupInputDefaultTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--variables")
        {
            if (args.Length == 2) VariableTests.Capture(args[1]); else VariableTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--particle-attributes")
        {
            if (args.Length == 2) ParticleAttributeTests.Capture(args[1]); else ParticleAttributeTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--two-point-transform")
        {
            TwoPointTransformTests.Run(args.Length == 2 ? args[1] : null);
            Console.WriteLine("Compose Vector2/3 and Transform Between Points definition, authoring, lowering, Render Graph and fixture checks passed.");
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--matrix-nodes")
        {
            MatrixNodeTests.Run(args.Length == 2 ? args[1] : null);
            Console.WriteLine("Matrix node authoring, persistence, compilation and fixture export checks passed.");
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--sprite-composition")
        {
            SpriteCompositionTests.Run(args.Length == 2 ? args[1] : null);
            Console.WriteLine("Sprite composition authoring, timing, persistence and package checks passed.");
            return;
        }
        if (args is ["--unity-gpu-fixtures", var unityGpuFixtures])
        {
            LiberaFx.Tests.UnityGpuFixtureExport.Run(unityGpuFixtures);
            return;
        }
        if (args is ["--sprite-inside"])
        {
            SpriteInsideTests.Run();
            return;
        }
        if (args.Length is 1 or 2 && args[0]=="--particle-sprite")
        {
            ParticleSpriteAnimationTests.Run(args.Length==2 ? args[1] : null);
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--sprite-editor")
        {
            SpriteEditorTests.Run(args.Length == 2 ? args[1] : null);
            Console.WriteLine("Sprite editor authoring, atlas preview and undo checks passed.");
            return;
        }
        if (args.Length is 1 or 2 && args[0] == "--solar-system")
        {
            SolarSystemSampleTests.Run(args.Length == 2 ? args[1] : null);
            Console.WriteLine("Solar system (Transform nodes with a Parent), saved project, render binding and motion fixture checks passed.");
            return;
        }
        if (args is ["--preview-protocol"])
        {
            PreviewProtocolTests.Run();
            Console.WriteLine("Preview protocol checks passed.");
            return;
        }
        if (args is ["--unity-mapped-package"])
        {
            CompiledPreviewProtocolTests.RunUnityMappedPackage();
            return;
        }
        if (args is ["--unreal-peer-mcp"])
        {
            UnrealPeerMcpTests.Run();
            return;
        }
        if (args is ["--spawnable-group"])
        {
            SpawnableGroupTests.Run();
            ContainingSpawnableInspectorTests.Run();
            RootLifecycleInspectorTests.Run();
            LiberaFx.Tests.LifecycleNodePresentationTests.Run();
            EditorInterfaceTests.VerifyContainerPresentation();
            Console.WriteLine("Spawnable Group checks passed.");
            return;
        }
        if (args is ["--particle-dynamic-rate"])
        {
            LiberaFx.Tests.ParticleDynamicRateTests.Run();
            return;
        }
        if (args is ["--gpu-editor"])
        {
            LiberaFx.Tests.GpuParticleEditorTests.Run();
            EditorInterfaceTests.VerifyParameterRows();
            return;
        }
        if (args is ["--window-layout"])
        {
            LiberaFx.Tests.DockLayoutTests.Run();
            LiberaFx.Tests.ViewSmokeTests.VerifyWindowLayoutViews();
            Console.WriteLine("Window menu, dock reopening, layout topology and preset persistence checks passed.");
            return;
        }
        if (args is ["--graph-type-diagnostics"])
        {
            LiberaFx.Tests.GraphTypeDiagnosticsTests.Run();
            LiberaFx.Tests.ViewSmokeTests.VerifyProblemsWindow();
            Console.WriteLine("Graph type diagnostics checks passed.");
            return;
        }
        if (args is ["--asset-render"])
        {
            LocalProjectCatalogTests.Run();
            LiberaFx.Tests.BuiltinMathCompilationTests.Run();
            AssetSceneProtocolTests.Run();
            AssetAuthoringTests.Run();
            SpriteEditorTests.Run();
            EffectSampleAuthoringTests.Run();
            Console.WriteLine("Portable math, asset protocol and render sample authoring checks passed.");
            return;
        }
        if (args is ["--inner-game-io"])
        {
            LiberaFx.Tests.InnerGameIoTests.Run();
            return;
        }
        // #369 R4 (root-as-spawnable.md section 8.5): the packages and scripts, and playing them. "reference" plays them on a Core without value routes.
        if (args is ["--inner-game-io-fixtures", var innerGameIoFolder])
        {
            LiberaFx.Tests.InnerGameIoFixtures.Write(innerGameIoFolder);
            return;
        }
        if (args is ["--inner-game-io-played", ..] && args.Length <= 2)
        {
            LiberaFx.Tests.InnerGameIoPlayed.Run(args.Length == 2 ? args[1] : "");
            return;
        }
        // #290: where an Output Signal was sent (docs/design/global-game-io.md section 7).
        // The Output Properties that go with an Output Signal (docs/design/game-api.md section 8).
        if (args is ["--signal-properties"])
        {
            LiberaFx.Tests.SignalPropertyTests.Run();
            return;
        }
        if (args is ["--particle-signals"]) // #402
        {
            LiberaFx.Tests.ParticleSignalTests.Run();
            return;
        }
        if (args is ["--emission-timing"]) // #346
        {
            LiberaFx.Tests.EmissionTimingTests.Run();
            return;
        }
        if (args is ["--branch"]) // #361
        {
            LiberaFx.Tests.BranchTests.Run();
            return;
        }
        if (args is ["--state-signals"]) // #352
        {
            LiberaFx.Tests.StateSignalTests.Run();
            return;
        }
        if (args is ["--signal-positions"])
        {
            LiberaFx.Tests.SignalPositionTests.Run();
            return;
        }
        if (args is ["--inner-game-io-signal-values"])
        {
            LiberaFx.Tests.InnerGameIoTests.SignalValues();
            return;
        }
        if (args is ["--global-game-io-fixtures", var globalFixtures])
        {
            LiberaFx.Tests.GlobalGameIoTests.WriteFixtures(globalFixtures);
            return;
        }
        if (args is ["--global-game-io"])
        {
            LiberaFx.Tests.GlobalGameIoTests.Run();
            return;
        }
        if (args is ["--global-game-io-ui"] or ["--global-game-io-ui", _])
        {
            LiberaFx.Tests.GlobalGameIoUiTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--shared-names-ui"] or ["--shared-names-ui", _])
        {
            LiberaFx.Tests.SharedPointNameUiTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--material-parameters-ui"] or ["--material-parameters-ui", _])
        {
            LiberaFx.Tests.MaterialParameterUiTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--settings-fonts"] or ["--settings-fonts", _])
        {
            SettingsFontsTests.Run(args.Length > 1 ? args[1] : null);
            return;
        }
        if (args is ["--runtime-integration"])
        {
            EditorInterfaceTests.VerifyGraphToolbars();
            CompiledPreviewProtocolTests.Run();
            PreviewTelemetryTests.Run();
            PreviewStatisticsTests.Run();
            McpParameterTests.Run();
            PreviewAssetMcpTests.Run();
            ProjectFileMcpTests.Run();
            ExecutionDebugPaneTests.Run();
            EditorInterfaceTests.VerifyParameterRows();
            Console.WriteLine("Preview protocol, native telemetry UI and MCP parameter checks passed.");
            return;
        }
        if (languageFixture is not null)
        {
            var localization = LiberaFx.Services.Settings.LocalizationService.Shared;
            var valid = args[1] == "ja";
            if (args[1] == "save-failure")
            {
                var model = new MainViewModel();
                var settings = new SettingsWindow { DataContext = model };
                settings.Show();
                try
                {
                    var languageList = settings.FindControl<ComboBox>("LanguageList")!;
                    languageList.SelectedItem = localization.Languages.Single(language => language.Id == "ja");
                    Avalonia.Threading.Dispatcher.UIThread.RunJobs();
                    if (localization.SelectedLanguage.Id != "en" || string.IsNullOrEmpty(localization.Status) ||
                        languageList.SelectedItem is not LiberaFx.Services.Settings.EditorLanguage selected ||
                        selected != localization.SelectedLanguage ||
                        Directory.EnumerateFiles(Path.Combine(LiberaFx.Services.Settings.AppDataDirectory.Root, "LiberaFx"), ".language-*.tmp").Any())
                        throw new InvalidOperationException("Failed language saves changed the UI or left temporary files.");
                }
                finally
                {
                    settings.Close();
                    model.DisposeStorageFiles();
                }
                Console.WriteLine("Language save failure checks passed.");
                return;
            }
            if (localization.SelectedLanguage.Id != (valid ? "ja" : "en"))
                throw new InvalidOperationException("Startup did not load the expected language.");
            localization.SelectedLanguage = localization.Languages.Single(language => language.Id == (valid ? "en" : "ja"));
            if (!valid && (localization.SelectedLanguage.Id != "en" || string.IsNullOrEmpty(localization.Status) ||
                          File.ReadAllText(Path.Combine(LiberaFx.Services.Settings.AppDataDirectory.Root, "LiberaFx", "language.json")) != languageFixture))
                throw new InvalidOperationException("Invalid language settings were overwritten or not safely rejected.");
            Console.WriteLine("Language startup and settings protection checks passed.");
            return;
        }
        // The editor checks below run with no arguments or with --editor-checks. Anything else is a switch this
        // program does not know or one given without its arguments: running the editor checks in its place would
        // report a pass for a suite that never ran.
        if (args.Length > 0 && args is not ["--editor-checks"])
            throw new ArgumentException($"Unknown switch or missing arguments: {string.Join(' ', args)}");
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = workspace.CreateNode(GraphNodeKind.Comment);
        var view = new GraphNodeView { DataContext = node };
        var window = new Window { Content = view };
        window.Show();
        try
        {
            var file = DispatchProxy.Create<IStorageFile, TestStorageFile>();
            var fake = (TestStorageFile)file;
            var import = typeof(GraphNodeView).GetMethod("AddCommentImageAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
            void Import(byte[] data)
            {
                fake.Data = data;
                ((Task)import.Invoke(view, [node, file])!).GetAwaiter().GetResult();
            }

            var png = Convert.FromBase64String(
                "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAFElEQVQIHWP8DwQMQMD4HwgYgAAAV9UH+14vURUAAAAASUVORK5CYII=");
            Import(png);
            if (view.Part<Image>("EmbeddedImage")!.Source is null)
                throw new InvalidOperationException("Valid comment image did not render.");
            var definition = node.Definition.Parameters.Single(item => item.Id == "image");
            var largePng = CreateLargeImage(PngBitmapEncoderOptions.Default);
            if (largePng.Length <= CommentImage.MaximumBytes)
                throw new InvalidOperationException("Large image fixture is too small.");
            Import(largePng);
            var original = node.GetParameterValue(definition).GetString();
            if (view.Part<Image>("EmbeddedImage")!.Source is null ||
                !view.Part<TextBlock>("ImageStatus")!.Text!.Contains("optimized") ||
                Convert.FromBase64String(original!).Length > CommentImage.MaximumBytes)
                throw new InvalidOperationException("A large PNG was not optimized and displayed.");
            var largeJpeg = CreateLargeImage(new JpegBitmapEncoderOptions { Quality = 100 });
            if (largeJpeg.Length <= CommentImage.MaximumBytes)
                throw new InvalidOperationException("Large JPEG fixture is too small.");
            Import(largeJpeg);
            original = node.GetParameterValue(definition).GetString();
            var embeddedJpeg = Convert.FromBase64String(original!);
            if (view.Part<Image>("EmbeddedImage")!.Source is null ||
                !view.Part<TextBlock>("ImageStatus")!.Text!.Contains("optimized") ||
                embeddedJpeg.Length > CommentImage.MaximumBytes ||
                embeddedJpeg[0] != 255 || embeddedJpeg[1] != 216)
                throw new InvalidOperationException("A large JPEG was not optimized and displayed.");
            Import(new byte[CommentImage.MaximumSourceBytes + 1]);
            if (!view.Part<TextBlock>("ImageStatus")!.Text!.Contains("16 MiB") ||
                node.GetParameterValue(definition).GetString() != original)
                throw new InvalidOperationException("Oversized image was not safely rejected.");
            Import([0, 1, 2, 3]);
            if (!view.Part<TextBlock>("ImageStatus")!.Text!.Contains("PNG or JPEG") ||
                node.GetParameterValue(definition).GetString() != original)
                throw new InvalidOperationException("Invalid image was not safely rejected.");
            Import(png[..24]);
            if (string.IsNullOrEmpty(view.Part<TextBlock>("ImageStatus")!.Text) ||
                node.GetParameterValue(definition).GetString() != original)
                throw new InvalidOperationException("Truncated image was not safely rejected.");
            Console.WriteLine("Comment image import checks passed.");
        }
        finally
        {
            window.Close();
        }
        GroupLibraryTests.Run();
        Console.WriteLine("Project profile and group library checks passed.");
        EditorInterfaceTests.Run();
        OperatorSkillTests.Run();
        MaterialAuthoringTests.Run();
        Console.WriteLine("Inspector actions and English/Japanese localization checks passed.");
        ProjectNodeCatalogTests.Run();
        Console.WriteLine("Layered project node catalog, quick search and retained history checks passed.");
        LogViewerTests.Run();
        Console.WriteLine("Plain log window, filter, search, clear and atomic export checks passed.");
        CommentMarkupTests.Run();
        Console.WriteLine("Comment text/Markdown/HTML and undoable task-list checks passed.");
        GroupCompilationTests.Run();
        GroupBoundaryTests.Run();
        Console.WriteLine("Latest/frozen group compilation and deterministic instance checks passed.");
        PreviewProtocolTests.Run();
        Console.WriteLine("Preview parameter deltas, slow-client baselines and TLS resynchronization checks passed.");
        CompiledPreviewProtocolTests.Run();
        PreviewTelemetryTests.Run();
        PreviewStatisticsTests.Run();
        McpParameterTests.Run();
        ProjectFileMcpTests.Run();
        Console.WriteLine("Compiled preview protocol, playback baselines and TLS transport checks passed.");
        TimelineTests.Run();
        CurveLutTests.Run();
        PlaybackLoopTests.Run();
        if (Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY") is { Length: > 0 })
            SignalTimelineTests.Run();
        Console.WriteLine("Timeline retiming, shared playhead and graph persistence checks passed.");
        LiberaFx.Tests.VectorArithmeticTests.Run();
        Console.WriteLine("Vector operations, explicit conversions and persistent multi-output Break pins passed.");
        LiberaFx.Tests.CustomNodeCompilationTests.Run();
        Console.WriteLine("Project-native parameter/signal node compilation and mixed port categories passed.");
        LiberaFx.Tests.GameIoCompilationTests.Run();
        Console.WriteLine("Root Game I/O compilation and metadata regressions passed.");
        LiberaFx.Tests.RenderGraphTests.Run();
    }

    private static byte[] CreateLargeImage(BitmapEncoderOptions options)
    {
        using var bitmap = new WriteableBitmap(new PixelSize(1024, 768), new Vector(96, 96),
            PixelFormat.Bgra8888, AlphaFormat.Premul);
        using (var pixels = bitmap.Lock())
        {
            var data = new byte[pixels.RowBytes * pixels.Size.Height];
            new Random(42).NextBytes(data);
            for (var index = 3; index < data.Length; index += 4) data[index] = 255;
            System.Runtime.InteropServices.Marshal.Copy(data, 0, pixels.Address, data.Length);
        }
        using var output = new MemoryStream();
        bitmap.Save(output, options);
        return output.ToArray();
    }
}

public class TestStorageFile : DispatchProxy
{
    public byte[] Data { get; set; } = [];

    protected override object? Invoke(MethodInfo? method, object?[]? args) =>
        method?.Name switch
        {
            nameof(IStorageFile.OpenReadAsync) => Task.FromResult<Stream>(new MemoryStream(Data, false)),
            nameof(IDisposable.Dispose) => null,
            _ => throw new NotSupportedException(method?.Name)
        };
}
