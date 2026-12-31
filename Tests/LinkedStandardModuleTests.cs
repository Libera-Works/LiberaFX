using System.Diagnostics;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;

// #331: linked standard modules resolve without any library folder, wherever the editor is not there to resolve them:
// the resolver itself, the live transfer to a running game, and the converter program on every bundled sample.
// Needs LIBERAFX_CONVERTER_EXE and a fresh liberafx_native.
internal static class LinkedStandardModuleTests
{
    // What a project of these samples registers: two of them read a shared name.
    private static readonly ProjectSettings Project = new(SharedPointNames: ParticleSamples.AllSharedNames);
    private static readonly string[] ReadSharedNames = [ParticleSamples.SharedChandelierName, ParticleSamples.SharedChainsName];

    private static readonly string Samples = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
    private static readonly JsonSerializerOptions Json = new() { Converters = { new JsonStringEnumConverter() } };

    public static void Run()
    {
        EveryStandardModule();
        SameIdInALibrary();
        AnOlderArrangementIsTheSameModule();
        AnEarlierRevision();
        RegisteredModule();
        LiveTransfer();
        try
        {
            Project.MakeCurrent();
            SamplesKeepTheirPackages();
            ConverterOnEverySample();
        }
        finally { ProjectSettings.Empty.MakeCurrent(); }
        Console.WriteLine("PASS linked standard modules: resolver, same id in a library, registered modules, live transfer, same packages as with the saved copies, converter on every sample.");
    }

    private static void EveryStandardModule()
    {
        var assets = new StandardGroupAssetLibrary().LoadAll(out var warnings);
        Require(warnings.Count == 0, string.Join(Environment.NewLine, warnings));
        Require(assets.Any(asset => asset.Id == BillboardGraphLibrary.AssetId) &&
            CpuParticleModuleLibrary.CommonModuleIds.All(id => assets.Any(asset => asset.Id == id)),
            "The standard library lists the modules made in code.");
        foreach (var asset in assets)
        {
            // The saved copy is empty: the result can only come from the library.
            var resolved = Resolve(Linked(asset) with { ChildGraph = new([], []) }, []);
            Require(resolved.GroupAsset == new GroupAssetReference(asset.Id, asset.Revision, asset.Locked) &&
                GraphSnapshot.EquivalentIgnoringIds(asset.Graph, resolved.ChildGraph!),
                $"The resolver does not give the standard module '{asset.Name}' as the editor knows it.");
        }
    }

    // A copy of a standard module in a --groups folder: equal content is accepted, anything else stops the build
    // rather than choosing one of the two.
    private static void SameIdInALibrary()
    {
        var directory = Path.Combine(AppDataDirectory.Root, "linked-standard-modules");
        Directory.CreateDirectory(directory);
        var library = new GroupAssetLibrary(directory);
        foreach (var id in new[] { CpuParticleModuleLibrary.NormalizeAgeId, CpuParticleModuleLibrary.InitializeParticleId, BillboardGraphLibrary.AssetId })
        {
            var asset = new StandardGroupAssetLibrary().Load(id);
            void Write(GroupAsset copy) => File.WriteAllBytes(library.PathFor(id), GroupAssetLibrary.SerializeAsset(copy));
            Write(asset);
            Require(GraphSnapshot.EquivalentIgnoringIds(asset.Graph, Resolve(Linked(asset), [library]).ChildGraph!),
                $"An equal copy of '{asset.Name}' in a library must be accepted.");
            Write(asset with { Graph = asset.Graph with { Nodes = [asset.Graph.Nodes[0] with { Name = "Changed" }, .. asset.Graph.Nodes.Skip(1)] } });
            Refused(() => Resolve(Linked(asset), [library]), "conflicting asset", $"a different copy of '{asset.Name}'");
            Write(asset with { Revision = asset.Revision + 1 });
            Refused(() => Resolve(Linked(asset), [library]), "conflicting asset", $"another revision of '{asset.Name}'");
        }
    }

    // #358: the standard modules were arranged again. A project or a library saved before that still builds.
    private static void AnOlderArrangementIsTheSameModule()
    {
        static GraphSnapshot Moved(GraphSnapshot graph) => graph with
        { Nodes = graph.Nodes.Select((node, index) => node with { X = index * 220 + 80, Y = 120 }).ToArray() };
        var module = StandardModuleInstance.Create(CpuParticleModuleLibrary.InitializeParticleId, Guid.NewGuid(), null, 0, 0);
        var input = module.Node.ChildGraph!.Nodes.First(node => node.Kind.Value == "GroupInputFloat");
        var definition = GraphNodeDefinition.Find(new("Float"))!;
        var constant = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Constant", 0, 0, definition.PortType, definition.PortCategory);
        GraphSnapshot Use(GraphSnapshot copy) => new([constant, module.Node with { ChildGraph = copy }],
            [new(constant.Id, module.Node.Id, GroupBoundarySchema.InputPortId(input.Id), definition.OutputPorts?.FirstOrDefault()?.Id)]);
        var now = new GroupCompilationResolver([]).Resolve(Use(module.Node.ChildGraph!));
        var before = new GroupCompilationResolver([]).Resolve(Use(Moved(module.Node.ChildGraph!)));
        Require(GraphSnapshot.ContentEquals(now, before), "A copy saved before a module was arranged again must resolve to the same module.");
        Refused(() => new GroupCompilationResolver([]).Resolve(Use(module.Node.ChildGraph! with
            { Nodes = [.. module.Node.ChildGraph!.Nodes.Select(node => node with { Name = node.Name + " changed" })] })), "cannot be matched", "a copy with other content");

        // Saved before the module was divided into blocks: no frames, and wires instead of named reroutes.
        var framed = StandardModuleInstance.Create(CpuParticleModuleLibrary.ColorOverLifeId, Guid.NewGuid(), null, 0, 0).Node;
        Require(framed.ChildGraph!.Nodes.Any(node => node.Kind == GraphNodeKind.Comment) && framed.ChildGraph.Nodes.Any(node => node.Kind.Value == "NamedRerouteUsage"),
            "The check needs a module in blocks.");
        var plain = GraphSnapshot.WithoutArrangement(framed.ChildGraph);
        Require(!plain.Nodes.Any(node => node.Kind == GraphNodeKind.Comment || node.Kind.Value.Contains("Reroute", StringComparison.Ordinal)) &&
            GraphSnapshot.SameModule(framed.ChildGraph, plain) && !GraphSnapshot.EquivalentIgnoringIds(framed.ChildGraph, plain, ignorePlaces: true), "The plain copy is the same module.");
        GraphSnapshot Start(GraphSnapshot copy) => new([framed with { ChildGraph = copy }], []);
        Require(GraphSnapshot.ContentEquals(new GroupCompilationResolver([]).Resolve(Start(framed.ChildGraph)), new GroupCompilationResolver([]).Resolve(Start(plain))),
            "A copy saved before a module was divided into blocks must resolve to the same module.");

        var library = new GroupAssetLibrary(Path.Combine(AppDataDirectory.Root, "linked-standard-modules-older"));
        var asset = new StandardGroupAssetLibrary().Load(CpuParticleModuleLibrary.NormalizeAgeId);
        Directory.CreateDirectory(Path.GetDirectoryName(library.PathFor(asset.Id))!);
        File.WriteAllBytes(library.PathFor(asset.Id), GroupAssetLibrary.SerializeAsset(asset with { Graph = Moved(asset.Graph) }));
        Require(GraphSnapshot.EquivalentIgnoringIds(asset.Graph, Resolve(Linked(asset), [library]).ChildGraph!, ignorePlaces: true),
            "A library copy that is only arranged differently is no conflict.");
    }

    // #389: Noise Force read the node Time, the particle's age then; revision 2 reads Particle Age. Revision 1 is still
    // there to compare a saved copy with, and a use with its own values takes the update and keeps them.
    private static void AnEarlierRevision()
    {
        var standard = new StandardGroupAssetLibrary();
        var (first, now) = (standard.LoadRevision(CpuParticleModuleLibrary.NoiseForceId, 1), standard.Load(CpuParticleModuleLibrary.NoiseForceId));
        static bool Reads(GroupAsset asset, string kind) => asset.Graph.Nodes.Any(node => node.Kind.Value == kind);
        Require(first.Revision == 1 && Reads(first, "Time") && !Reads(first, "CpuParticleAge") &&
            now.Revision == 2 && Reads(now, "CpuParticleAge") && !Reads(now, "Time"), "Noise Force has both revisions.");
        Refused(() => { try { standard.LoadRevision(now.Id, 3); } catch (FileNotFoundException error) { throw new InvalidDataException(error.Message); } },
            "", "a revision that never was");
        var strength = first.Graph.ExposedItems!.Single(item => item.Name == "Strength");
        GroupInstanceValue[] values = [new(strength.Id, [new(JsonSerializer.SerializeToElement(14d))])];
        Require(GroupExposedItems.ValuesWithoutPlace(values, first.Graph, now.Graph).Count == 0, "Every setting of Noise Force is in revision 2.");
        Require(Resolve(Linked(first), []).GroupAsset?.Revision == 2, "A use without own values takes revision 2 by itself.");
        Refused(() => Resolve(Linked(first) with { GroupOverrides = values }, []), "Group updates available", "revision 1 with own values");
    }

    private static void RegisteredModule()
    {
        var (standard, asset) = Registered();
        var node = Linked(asset) with { ChildGraph = new([], []) };
        Require(GraphSnapshot.EquivalentIgnoringIds(asset.Graph, Resolve(node, [], standard).ChildGraph!),
            "A registered module resolves with the library it was registered in.");
        // The converter registers nothing: a module only a running editor knows is an error there, never an old copy.
        Refused(() => Resolve(node, []), "was not found", "a module nobody registered");
    }

    private static void LiveTransfer()
    {
        // Apply (a test instance) refuses effects with signals or child templates, so it gets the module alone;
        // Transfer takes whole assets, so it gets the samples.
        var module = Linked(new StandardGroupAssetLibrary().Load(CpuParticleModuleLibrary.NormalizeAgeId));
        Require(LiveGameGraphCompiler.Compile(new(new GraphSnapshot([module], []), "Normalize Age")).Length > 0, "The test instance compiles.");
        foreach (var name in new[] { "CpuFountain", "GpuStandardModules" })
        {
            var sample = Sample(name);
            Require(All(sample).Any(node => node.GroupAsset is { } link && CpuParticleModuleLibrary.TryCreate(link.Id, out _)),
                $"The live transfer check needs a sample that links a module made in code; {name} has none.");
            Require(LiveGameGraphCompiler.CompileAssetOverride(new(sample with { AssetId = Guid.NewGuid() }, name), "Godot").Length > 0,
                "The asset override compiles.");
        }
        var (standard, asset) = Registered();
        var registered = new GraphSnapshot([Linked(asset)], []) { AssetId = Guid.NewGuid() };
        Require(LiveGameGraphCompiler.Compile(new(registered, "Registered", StandardGroups: standard)).Length > 0 &&
            LiveGameGraphCompiler.CompileAssetOverride(new(registered, "Registered", StandardGroups: standard), "Godot").Length > 0,
            "The live transfer knows the modules registered in the editor.");
    }

    // The converter takes the library's module, the editor's export takes the copy saved in the file. Both are the same
    // revision, so the packages are the same bytes but for the ids of the nodes inside the module (and the ids compiling
    // derives from them): a saved copy has the ids it was placed with, the resolver makes its own (DeriveId). Giving the
    // saved copy the resolver's ids must therefore give the resolver's package exactly.
    private static void SamplesKeepTheirPackages()
    {
        var compared = 0;
        foreach (var name in SampleNames())
        {
            var saved = Sample(name);
            if (!All(saved).Any(node => node.GroupAsset is not null)) continue;
            var resolved = Resolved(saved, name);
            var renamed = new StringBuilder(JsonSerializer.Serialize(saved, Json));
            foreach (var (before, after) in All(saved).Zip(All(resolved)))
            {
                Require(before.GroupAsset is not { } link || link.Id == after.GroupAsset!.Id && link.Revision == after.GroupAsset.Revision &&
                    GraphSnapshot.EquivalentIgnoringIds(before.ChildGraph!, after.ChildGraph!),
                    $"{name}: the saved copy of '{before.Name}' is not the standard module of the same revision; save the sample again.");
                if (before.Id == after.Id) continue;
                renamed.Replace(before.Id.ToString("D"), after.Id.ToString("D")).Replace(before.Id.ToString("N"), after.Id.ToString("N"));
            }
            var expected = EnginePackageExport.Compile(JsonSerializer.Deserialize<GraphSnapshot>(renamed.ToString(), Json)!, name);
            var actual = EnginePackageExport.Compile(resolved, name);
            Require(expected.Count == actual.Count && expected.Zip(actual).All(pair =>
                pair.First.FileName == pair.Second.FileName && pair.First.Bytes.AsSpan().SequenceEqual(pair.Second.Bytes)),
                $"{name}: the package with the library's modules differs from the one with the saved copies in more than node ids.");
            compared++;
        }
        Require(compared > 30, $"Only {compared} samples link a standard module; the comparison needs them.");
    }

    // As Converter/Cli does: what the resolver leaves out comes from the project.
    private static GraphSnapshot Resolved(GraphSnapshot saved, string name) => new GroupCompilationResolver([]).Resolve(saved, SamplePath(name)) with
    {
        ResourceIdentities = saved.ResourceIdentities, TargetEngines = saved.TargetEngines, SortGroups = saved.SortGroups,
        LodLevels = saved.LodLevels, AssetId = saved.AssetId
    };

    // #74: what the program writes is what the package compiler gives in this process, byte for byte. With
    // SamplesKeepTheirPackages: the package the editor exports, which the engines' tests of the samples play.
    private static void ConverterOnEverySample()
    {
        var root = Path.Combine(Path.GetTempPath(), "liberafx-samples-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(root);
            // Tools/Compare-ConverterPackages.py converts them in this project.
            var kept = ProjectSettingsFile.Load(Path.Combine(GodotPackagePreviewTests.FindRepositoryRoot(), "Tests", "Fixtures", "Samples", "project.lfxsettings"));
            Require(SharedPointNames.Serialize(kept.EffectiveSharedPointNames) == SharedPointNames.Serialize(Project.EffectiveSharedPointNames),
                "Tests/Fixtures/Samples/project.lfxsettings does not have the shared names that the bundled samples read (ParticleSamples.AllSharedNames).");
            var (file, output) = (Path.Combine(root, "project.lfxsettings"), Path.Combine(root, "all"));
            ProjectSettingsFile.Save(file, Project);
            var (code, errors) = RunConverter("batch", Samples, output, "--project", file);
            Require(code == 0 && errors.Length == 0, $"The converter refused bundled samples, or warns about them:\n{errors}");
            foreach (var name in SampleNames()) Same(name, output);

            // Every setting that changes a package counts, not only the names.
            var other = Project with
            {
                RenderTargetSlots = [.. RenderTargets.DefaultSlots.Select(slot => slot with { DepthTest = !slot.DepthTest })],
                DefaultQualityTier = 1, LodTransition = 1.5, MathPrecision = MathPrecision.Exact
            };
            ProjectSettingsFile.Save(file, other);
            const string slots = "DistortionShockwave";
            foreach (var name in ReadSharedNames.Append(slots))
            {
                // Without the project: the two that read a shared name are refused, and the third has another package.
                var plain = Path.Combine(root, "plain");
                (code, errors) = RunConverter("convert", SamplePath(name), Path.Combine(plain, name + ".lfxp"));
                Require(name == slots ? code == 0 : code == 1 && errors.Contains("is not registered in this project", StringComparison.Ordinal),
                    $"{name} without a project: exit code {code}, {errors}");
                var with = Path.Combine(root, "other");
                (code, errors) = RunConverter("convert", SamplePath(name), Path.Combine(with, name + ".lfxp"), "--project", file);
                Require(code == 0, $"{name} with the project: {errors}");
                other.MakeCurrent();
                Same(name, with);
                foreach (var path in Directory.GetFiles(with, name + ".*"))
                    Require(!File.ReadAllBytes(path).AsSpan().SequenceEqual(File.ReadAllBytes(Path.Combine(name == slots ? plain : output, Path.GetFileName(path)))),
                        $"{Path.GetFileName(path)} does not follow the settings of the project.");
            }
        }
        finally
        {
            if (Directory.Exists(root)) Directory.Delete(root, recursive: true);
        }
    }

    private static void Same(string name, string output)
    {
        foreach (var file in EnginePackageExport.Compile(Resolved(Sample(name), name), name))
            Require(File.Exists(Path.Combine(output, file.FileName)) && File.ReadAllBytes(Path.Combine(output, file.FileName)).AsSpan().SequenceEqual(file.Bytes),
                $"The converter's {file.FileName} is not the package the editor's compiler makes from the same sample.");
    }

    private static (int Code, string Errors) RunConverter(params string[] arguments)
    {
        var start = new ProcessStartInfo(TestEnvironment.ConverterExecutable(), arguments)
        { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true };
        start.Environment["LIBERAFX_PREVIEW_NATIVE_LIBRARY"] = TestEnvironment.NativeLibrary();
        using var process = Process.Start(start) ?? throw new InvalidOperationException("Could not start the converter.");
        var written = process.StandardOutput.ReadToEndAsync();
        var reported = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(300000))
        {
            process.Kill(entireProcessTree: true);
            throw new InvalidOperationException("The converter did not finish in 5 minutes.");
        }
        _ = written.GetAwaiter().GetResult();
        return (process.ExitCode, reported.GetAwaiter().GetResult());
    }

    private static (StandardGroupAssetLibrary Standard, GroupAsset Asset) Registered()
    {
        var standard = new StandardGroupAssetLibrary();
        var source = standard.Load(CpuParticleModuleLibrary.NormalizeAgeId);
        var asset = source with { Id = Guid.Parse("29990000-0000-4000-8000-000000000331"), Name = "Registered module" };
        standard.Register(new StandardGroupModuleDefinition(asset, standard.Metadata(source.Id)! with { Id = asset.Id, Parameters = [] }));
        return (standard, asset);
    }

    private static GraphNodeSnapshot Linked(GroupAsset asset)
    {
        var definition = GraphNodeDefinition.Find(GraphNodeKind.GraphGroup)!;
        return new(Guid.NewGuid(), definition.Kind, asset.Name, 0, 0, definition.PortType, definition.PortCategory,
            ChildGraph: asset.Graph, GroupAsset: new(asset.Id, asset.Revision, asset.Locked));
    }

    private static GraphNodeSnapshot Resolve(GraphNodeSnapshot node, GroupAssetLibrary[] libraries, StandardGroupAssetLibrary? standard = null) =>
        new GroupCompilationResolver(libraries, standard: standard).Resolve(new GraphSnapshot([node], [])).Nodes.Single();

    private static IEnumerable<string> SampleNames() =>
        Directory.GetFiles(Samples, "*.lfxproj").Select(path => Path.GetFileNameWithoutExtension(path)).Order(StringComparer.Ordinal);

    private static string SamplePath(string name) => Path.Combine(Samples, name + ".lfxproj");

    private static GraphSnapshot Sample(string name)
    {
        using var stream = new MemoryStream(File.ReadAllBytes(SamplePath(name)));
        return ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
    }

    private static IEnumerable<GraphNodeSnapshot> All(GraphSnapshot graph) =>
        graph.Nodes.SelectMany(node => new[] { node }.Concat(node.ChildGraph is { } child ? All(child) : []));

    private static void Refused(Action action, string message, string what)
    {
        try { action(); }
        catch (InvalidDataException ex) when (ex.Message.Contains(message, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"The resolver must refuse {what} ('{message}').");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
