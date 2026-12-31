using LiberaFx.Services.Assets;
using LiberaFx.Services.Native;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.Converter.Gpu;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;

// #192: whether an emitter can use the inside or the edge of a shape is seen on its faces, which Core makes.
EmitShapes.Measure = LiberaFx.Services.PointSets.ShapeMeasure.Of;
return await Converter.RunAsync(args);

internal static class Converter
{
    public static async Task<int> RunAsync(string[] args)
    {
        if (args is ["--help"] or ["-h"])
        {
            Usage(Console.Out);
            return 0;
        }
        if (args is ["shaders", .. var shaderOptions])
        {
            try { return ShaderCommand.Run(shaderOptions); }
            catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or System.Text.Json.JsonException)
            {
                Console.Error.WriteLine(exception.Message);
                return 1;
            }
        }
        if (args is ["parameters", .. var parameterOptions]) return ParametersCommand.Run(parameterOptions);
        if (args is ["globals", .. var globalOptions]) return GlobalsCommand.Run(globalOptions);
        if (args is [("slots" or "globals-list") and var blockCommand, .. var blockOptions]) return ProjectBlockCommand.Run(blockCommand, blockOptions);
        if (args is ["inspect", .. var inspectOptions]) return await InspectCommand.RunAsync(inspectOptions);
        if (args is ["upgrade", var upgradeInput, .. var upgradeOptions]) return await UpgradeCommand.RunAsync(upgradeInput, upgradeOptions);
        if (args is ["bake", var bakeInput, var bakeOutput, .. var bakeOptions])
        {
            try { return await BakeAsync(Path.GetFullPath(bakeInput), Path.GetFullPath(bakeOutput), bakeOptions); }
            catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or
                System.Text.Json.JsonException or DllNotFoundException or EntryPointNotFoundException)
            {
                Console.Error.WriteLine(exception.Message);
                return 1;
            }
        }
        if (args is ["batch", "--list", var listFile, var listOutput, .. var listOptions])
            args = ["batch-list", listFile, listOutput, .. listOptions];
        if (args.Length < 3 || args[0] is not ("convert" or "batch" or "batch-list"))
        {
            Usage(Console.Error);
            return 2;
        }

        try
        {
            var input = Path.GetFullPath(args[1]);
            var output = Path.GetFullPath(args[2]);
            var force = false;
            var embedded = false;
            string? resourceMap = null, bindingSnapshot = null, targetEngine = null, targetProject = null;
            string? projectSettings = null, targetRenderers = null;
            var nodeFolders = new List<string>();
            var written = new List<GraphNodeDefinition>();
            var trusted = new HashSet<(string Pack, string Hash)>();
            var libraries = new List<GroupAssetLibrary>();
            for (var index = 3; index < args.Length; index++)
            {
                switch (args[index])
                {
                    case "--force": force = true; break;
                    case "--embedded-groups": embedded = true; break;
                    case "--resource-map" when index + 1 < args.Length && resourceMap is null:
                        resourceMap = Path.GetFullPath(args[++index]); break;
                    case "--binding-snapshot" when index + 1 < args.Length && bindingSnapshot is null:
                        bindingSnapshot = Path.GetFullPath(args[++index]); break;
                    case "--target-engine" when index + 1 < args.Length && targetEngine is null:
                        targetEngine = args[++index]; break;
                    case "--target-project" when index + 1 < args.Length && targetProject is null:
                        targetProject = args[++index]; break;
                    case "--groups" when index + 1 < args.Length && !args[index + 1].StartsWith("--", StringComparison.Ordinal):
                        libraries.Add(new GroupAssetLibrary(Path.GetFullPath(args[++index])));
                        break;
                    case "--nodes" when index + 1 < args.Length && !args[index + 1].StartsWith("--", StringComparison.Ordinal):
                        nodeFolders.Add(Path.GetFullPath(args[++index]));
                        written.AddRange(GraphNodeDefinition.LoadDirectory(nodeFolders[^1], out var warnings));
                        if (warnings.Count != 0) throw new InvalidDataException(string.Join(Environment.NewLine, warnings));
                        break;
                    case "--project" when index + 1 < args.Length && !args[index + 1].StartsWith("--", StringComparison.Ordinal) && projectSettings is null:
                        projectSettings = Path.GetFullPath(args[++index]); break;
                    case "--target-renderers" when index + 1 < args.Length && !args[index + 1].StartsWith("--", StringComparison.Ordinal) && targetRenderers is null:
                        targetRenderers = args[++index]; break;
                    case "--trust-pack" when index + 1 < args.Length:
                        // The content, not only the name: a script goes on with the DLL it was written for, and stops with any other.
                        if (args[++index].Split('=') is not [{ Length: > 0 } pack, var hash] || !NodePackAssembly.IsHash(hash.ToLowerInvariant()) || trusted.Any(item => item.Pack == pack) || !trusted.Add((pack, hash.ToLowerInvariant())))
                            throw new InvalidDataException($"--trust-pack needs <pack id>=<SHA-256 of its DLL>, once for each pack, not '{args[index]}'.");
                        break;
                    default: Usage(Console.Error); return 2;
                }
            }
            var settings = projectSettings is null ? null : UseProject(projectSettings);
            // #391: which nodes the project's renderers do not draw. The option is for a build machine without a project settings file, or for another choice.
            if (targetRenderers is not null) TargetRenderers.Current = TargetRenderers.Read(targetRenderers, TargetRenderers.Current);
            ProjectNodePacks.Use(nodeFolders, settings?.Owner, settings?.NodePacksOff, trusted);
            PackNodes.Load(written, out var unmade);
            if (unmade.Count != 0) throw new InvalidDataException(string.Join(Environment.NewLine, unmade));
            foreach (var (id, hash) in trusted)
                if (ProjectNodePacks.Found.FirstOrDefault(item => item.Pack?.Id == id)?.Pack is not { Assembly: { } dll })
                    throw new InvalidDataException($"--trust-pack: no usable pack '{id}' with a DLL is in the --nodes folders.{string.Concat(ProjectNodePacks.Found.Where(item => item.Error is not null).Select(item => " " + item.Error))}");
                else if (dll.Hash != hash)
                    throw new InvalidDataException($"--trust-pack: '{dll.Path}' is not the file that was allowed. Its SHA-256 is {dll.Hash}, not {hash}.");
            ExportOptions? export = null;
            if (resourceMap is not null || bindingSnapshot is not null || targetEngine is not null || targetProject is not null)
            {
                if (args[0] != "convert" || bindingSnapshot is null ||
                    string.IsNullOrWhiteSpace(targetEngine) || !Guid.TryParse(targetProject, out var projectId) ||
                    projectId == Guid.Empty || !Path.GetExtension(output).Equals(".lfxrm", StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("Resource manifest export requires convert, .lfxrm, --binding-snapshot, --target-engine and --target-project; --resource-map is optional when the project stores its identity document.");
                export = new(resourceMap, bindingSnapshot, new(targetEngine, projectId));
            }
            else if (Path.GetExtension(output).Equals(".lfxrm", StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("Resource manifest export requires explicit mapping, snapshot and target project options.");
            }
            if (args[0] == "convert" && export is null &&
                !Path.GetExtension(output).Equals(EffectBinary.FileExtension, StringComparison.OrdinalIgnoreCase) &&
                !Path.GetExtension(output).Equals(EffectBundle.FileExtension, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidDataException("Compiled effects use .lfxp (or .lfxbundle); choose a .lfxp or .lfxbundle output path.");
            }
            var resolver = new GroupCompilationResolver(libraries, embedded);
            if (args[0] == "convert")
                return await ConvertAsync(input, output, force, resolver, export) ? 0 : 1;
            if (args[0] == "batch-list") return await ConvertListAsync(input, output, force, resolver);
            if (!Directory.Exists(input))
            {
                Console.Error.WriteLine($"Input directory not found: {input}");
                return 1;
            }
            var options = new EnumerationOptions
            {
                RecurseSubdirectories = true,
                AttributesToSkip = FileAttributes.ReparsePoint,
                IgnoreInaccessible = false
            };
            var files = Directory.EnumerateFiles(input, "*.lfxproj", options)
                .OrderBy(path => path, StringComparer.Ordinal).ToArray();
            if (files.Length == 0)
            {
                Console.Error.WriteLine("No .lfxproj files found.");
                return 1;
            }
            var failed = false;
            foreach (var file in files)
            {
                var target = Path.ChangeExtension(Path.Combine(output, Path.GetRelativePath(input, file)), EffectBinary.FileExtension);
                if (!await ConvertAsync(file, target, force, resolver)) failed = true;
            }
            return failed ? 1 : 0;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or NotSupportedException or InvalidDataException or System.Text.Json.JsonException)
        {
            Console.Error.WriteLine(ex.Message);
            return 1;
        }
    }

    private static ProjectSettings UseProject(string path)
    {
        // A missing file would read as empty settings; here it is a wrong path.
        if (!File.Exists(path)) throw new FileNotFoundException($"The project settings file {path} does not exist.");
        var settings = ProjectSettingsFile.Load(path);
        GlobalGameIo.RequireIds(settings.EffectiveGlobalGameIo, path);
        settings.MakeCurrent();
        return settings;
    }

    // #110: bakes one Simulation Field of a project into an LFBK file (docs/design/bake.md). The settings default
    // to the ones saved on the node (Bake Seconds, Bake Frames per Second, Bake Loops).
    private static async Task<int> BakeAsync(string input, string output, string[] options)
    {
        string? field = null, native = null, flowMap = null, sdf = null, pointSet = null;
        double? seconds = null;
        int? fps = null;
        bool? loop = null;
        var force = false;
        for (var index = 0; index < options.Length; index++)
        {
            string Next() => index + 1 < options.Length ? options[++index] : throw new InvalidDataException($"{options[index]} needs a value.");
            switch (options[index])
            {
                case "--field": field = Next(); break;
                case "--flow-map": flowMap = Next(); break;
                case "--sdf": sdf = Next(); break;
                case "--point-set": pointSet = Next(); break;
                case "--seconds": seconds = double.Parse(Next(), System.Globalization.CultureInfo.InvariantCulture); break;
                case "--fps": fps = int.Parse(Next(), System.Globalization.CultureInfo.InvariantCulture); break;
                case "--loop": loop = true; break;
                case "--native": native = Path.GetFullPath(Next()); break;
                case "--project": UseProject(Path.GetFullPath(Next())); break;
                case "--force": force = true; break;
                default: Usage(Console.Error); return 2;
            }
        }
        if (new[] { field, flowMap, sdf, pointSet }.Count(item => item is not null) != 1)
            throw new InvalidDataException("bake needs one of --field <Simulation Field name>, --flow-map <Flow Map Field node name>, --sdf <SDF Field name> or --point-set <Point Set name>.");
        if (!force && File.Exists(output)) throw new IOException($"Output already exists: {output}");
        native ??= Path.Combine(AppContext.BaseDirectory, OperatingSystem.IsWindows() ? "liberafx_native.dll"
            : OperatingSystem.IsMacOS() ? "libliberafx_native.dylib" : "libliberafx_native.so");
        await using var stream = File.OpenRead(input);
        var project = await ProjectDocumentReader.LoadAsync(stream, withHistory: false);
        if (pointSet is not null)
        {
            var root = LiberaFx.Models.Graph.ShapeCards.ExpandRoot(project.Graph);
            var attributeGraph = LiberaFx.Models.Graph.GraphLayers.Find(root, LiberaFx.Models.Graph.GraphLayer.Attribute)?.ChildGraph;
            var outputNode = attributeGraph?.Nodes.FirstOrDefault(node => node.Kind.Value == LiberaFx.Converter.Cpu.PointSetTable.OutputKind &&
                node.Parameters?.FirstOrDefault(item => item.Id == "name")?.Value.GetString()?.Trim() == pointSet)
                ?? throw new InvalidDataException($"No Point Set Output named '{pointSet}'.");
            var frozen = LiberaFx.Services.Bake.PointSetBaker.Freeze(root, outputNode, native);
            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(output))!);
            await File.WriteAllBytesAsync(output, frozen);
            Console.WriteLine($"{input} [{pointSet}] -> {output} ({frozen.Length} bytes)");
            return 0;
        }
        if (sdf is not null)
        {
            var fieldGraph = LiberaFx.Models.Graph.GraphLayers.Find(project.Graph, LiberaFx.Models.Graph.GraphLayer.Field)?.ChildGraph;
            var sdfNode = fieldGraph?.Nodes.FirstOrDefault(node => node.Kind.Value == LiberaFx.Converter.Cpu.WorldFieldTable.SdfKind &&
                node.Parameters?.FirstOrDefault(item => item.Id == "fieldName")?.Value.GetString()?.Trim() == sdf)
                ?? throw new InvalidDataException($"No SDF Field named '{sdf}'.");
            var grid = LiberaFx.Services.Bake.SdfBaker.Bake(project.Graph, sdfNode, Path.GetDirectoryName(Path.GetFullPath(input)));
            Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(output))!);
            await File.WriteAllBytesAsync(output, grid);
            Console.WriteLine($"{input} [{sdf}] -> {output} ({grid.Length} bytes)");
            return 0;
        }
        if (flowMap is not null)
        {
            static IEnumerable<LiberaFx.Models.Graph.GraphNodeSnapshot> All(LiberaFx.Models.Graph.GraphSnapshot graph) =>
                graph.Nodes.SelectMany(node => new[] { node }.Concat(node.ChildGraph is { } child ? All(child) : []));
            var flowNode = All(project.Graph).FirstOrDefault(node => LiberaFx.Models.Graph.FlowMapFieldSchema.Is(node.Kind) && node.Name == flowMap)
                ?? throw new InvalidDataException($"No Flow Map Field node named '{flowMap}'.");
            var flowResult = LiberaFx.Services.Bake.FlowMapBaker.Bake(project.Graph, flowNode, native);
            Directory.CreateDirectory(Path.GetDirectoryName(output)!);
            await File.WriteAllBytesAsync(output, flowResult.Png);
            await File.WriteAllBytesAsync(Path.ChangeExtension(output, LiberaFx.Services.Bake.BakeFile.FileExtension), flowResult.Baked);
            Console.WriteLine($"{input} [{flowMap}] -> {output} (scale {flowResult.Scale.ToString(System.Globalization.CultureInfo.InvariantCulture)} m/s)");
            return 0;
        }
        var node = LiberaFx.Services.Bake.FieldBaker.FindFieldNode(project.Graph, field!)
            ?? throw new InvalidDataException($"'{field}' is not a Simulation Field of this project.");
        var saved = LiberaFx.Services.Bake.FieldBaker.SettingsFrom(node);
        var settings = saved with { Seconds = seconds ?? saved.Seconds, FramesPerSecond = fps ?? saved.FramesPerSecond, Loop = loop ?? saved.Loop };
        var bytes = LiberaFx.Services.Bake.FieldBaker.Bake(project.Graph, settings, native);
        Directory.CreateDirectory(Path.GetDirectoryName(output)!);
        await File.WriteAllBytesAsync(output, bytes);
        Console.WriteLine($"{input} [{field}] -> {output} ({bytes.Length} bytes)");
        return 0;
    }

    private static void Usage(TextWriter writer)
    {
        writer.WriteLine("Usage: LiberaFxConverter convert <input.lfxproj> <output.lfxp|output.lfxbundle|output.lfxrm> [options]");
        writer.WriteLine("       LiberaFxConverter batch <input-directory> <output-directory> [options]");
        writer.WriteLine("       LiberaFxConverter bake <input.lfxproj> <output.lfxbake> --field <name> [--seconds <s>] [--fps <n>] [--loop] [--native <library>] [--project <project.lfxsettings>] [--force]");
        writer.WriteLine("       LiberaFxConverter bake <input.lfxproj> <output.png> --flow-map <Flow Map Field node name> [--native <library>] [--project <project.lfxsettings>] [--force]");
        writer.WriteLine("       LiberaFxConverter bake <input.lfxproj> <output.lfxbake> --sdf <SDF Field name> [--project <project.lfxsettings>] [--force]");
        writer.WriteLine("       LiberaFxConverter bake <input.lfxproj> <output.lfxbake> --point-set <Point Set name> [--native <library>] [--project <project.lfxsettings>] [--force]");
        writer.WriteLine("Bake: runs the effect headless from 0 s at 1/60 s steps and writes the Simulation Field's velocity grid as an LFBK file; settings default to the node's Bake values.");
        writer.WriteLine("       LiberaFxConverter upgrade <file or folder> [--check] [--report <file.json>]");
        writer.WriteLine("Upgrade: brings projects, modules and libraries of an earlier version into today's form, with their Undo histories, and keeps each original beside the new file as <name>.v<N>.<extension>~. --check writes nothing and ends with 1 when something is old.");
        writer.WriteLine("       LiberaFxConverter inspect <input.lfxproj> (--pyxis | --vela [--shaders <folder>]) [--engine <unreal|unity|godot>] [--output <file>]");
        writer.WriteLine("Inspect: shows the programs of the effect as Pyxis, the instructions between the graph and a packet: one line for each, with the line of the effect that it comes from. --vela shows the Spawn and Update programs of GPU Particles as shader text, one statement for each instruction; --shaders writes a whole shader for each one, for the engine that --engine names. It writes no package.");
        writer.WriteLine("       LiberaFxConverter batch --list <effects.txt> <output-directory> [options]");
        writer.WriteLine("       LiberaFxConverter batch-list <effects.txt> <output-directory> [options]");
        writer.WriteLine("List: one input project per line, optionally TAB + relative output.lfxp. Input paths are relative to the list file. Blank lines and # comments are ignored.");
        writer.WriteLine("Every graph (Spawnable Groups, Direct Draws, CPU/GPU particles, Fluid 2D/3D, World Fields, Topologies, Point Sets) uses the same package compiler as the editor.");
        writer.WriteLine("Options: --force  --groups <directory> (repeatable)  --nodes <directory> (repeatable)  --project <project.lfxsettings>  --target-renderers <id,id>  --trust-pack <pack id>=<sha256> (repeatable)  --embedded-groups");
        writer.WriteLine("--project names the project settings file. The packages are then those that the editor makes with this project: shared Point Set names, render target slots, quality tiers, LOD presets, Global Game I/O, math precision, and without the node packs that the project does not use (nodePacksOff).");
        writer.WriteLine("--target-renderers <engine/renderer,...> names the renderers the game can run with, instead of the list in --project. For each one that does not draw the whole effect, one warning says which nodes; the effect is converted all the same.");
        writer.WriteLine("--trust-pack <pack id>=<sha256> (repeatable) allows the DLL of a node pack to run, when its content has this SHA-256. A DLL is a program; without this option none runs, whatever the project says.");
        writer.WriteLine("Linked groups use the latest library versions by default. --embedded-groups explicitly uses frozen embedded versions.");
        writer.WriteLine("The standard modules need no option. A --groups copy of one is accepted when equal and refused when different.");
        writer.WriteLine("Only upgrade modifies source projects and group libraries.");
        writer.WriteLine("All effect exports use .lfxp packages, including simple graphs, lifecycle and runtime Signal timeline keys.");
        writer.WriteLine("Soft Point Set libraries are written as .lfxpts files beside the package; an output named *.lfxbundle writes one bundle per engine (the effect and its .lfxpts files; the engine binds them on import).");
        writer.WriteLine("Mapped .lfxrm: [--resource-map <file>] --binding-snapshot <file> --target-engine <engine> --target-project <guid>");
        writer.WriteLine("The project identity document is used unless an identical --resource-map is supplied. Snapshot assertions are not live verification.");
        writer.WriteLine("       LiberaFxConverter shaders [--verify] [--root <repository>] [--plugins <directory>]");
        writer.WriteLine("       LiberaFxConverter shaders --project <project.lfxsettings> --nodes <directory> --outdir <directory> [--engine godot|unity] (#327)");
        writer.WriteLine("       LiberaFxConverter parameters --project <project.lfxsettings> --plugin unreal|unity|godot --outdir <directory> [--verify]");
        writer.WriteLine("Parameters: write the shader files of the project's material parameters; --verify writes nothing and exits with 1 when they are stale.");
        writer.WriteLine("       LiberaFxConverter globals --project <project.lfxsettings> --plugin unreal|unity|godot|c --outdir <directory> [--verify]");
        writer.WriteLine("Globals: write the ids and typed functions of the project's Global Game I/O for game code; --verify as above.");
        writer.WriteLine("       LiberaFxConverter slots --project <project.lfxsettings> --output <file> [--verify]");
        writer.WriteLine("Slots: write the project's render target slots as the binary block that a game reads; --verify as above.");
        writer.WriteLine("       LiberaFxConverter globals-list --project <project.lfxsettings> --output <file> [--verify]");
        writer.WriteLine("Globals list: the same for the project's Global Game I/O (names, types and initial values).");
        writer.WriteLine("Shaders: generate engine shaders from Core/Shared/Shaders modules (Libera Shader SDK); --verify only reports stale files.");
    }

    private sealed record ExportOptions(string? ResourceMap, string Snapshot, EngineProjectIdentity Project);

    private static async Task<int> ConvertListAsync(string list, string output, bool force, GroupCompilationResolver resolver)
    {
        if (new FileInfo(list).Length > 4 * 1024 * 1024) throw new InvalidDataException("The input list exceeds 4 MiB.");
        var comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
        var comparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
        var listDirectory = Path.GetDirectoryName(list)!;
        var root = Path.TrimEndingDirectorySeparator(output);
        var rootPrefix = Path.EndsInDirectorySeparator(root) ? root : root + Path.DirectorySeparatorChar;
        var jobs = new List<(string Source, string Target)>();
        var targets = new HashSet<string>(comparer);
        var lineNumber = 0;
        foreach (var raw in await File.ReadAllLinesAsync(list))
        {
            lineNumber++;
            var line = raw.Trim();
            if (line.Length == 0 || line.StartsWith('#')) continue;
            if (jobs.Count >= 10000) throw new InvalidDataException("The input list exceeds 10000 projects.");
            var parts = line.Split('\t');
            if (parts.Length > 2) throw new InvalidDataException($"Line {lineNumber}: expected input and optional TAB-separated output.");
            var source = Path.GetFullPath(parts[0].Trim().Trim('"'), listDirectory);
            if (!Path.GetExtension(source).Equals(".lfxproj", StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException($"Line {lineNumber}: input must be a .lfxproj file.");
            var relative = parts.Length == 2 ? parts[1].Trim().Trim('"') : Path.ChangeExtension(Path.GetFileName(source), EffectBinary.FileExtension);
            if (string.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative))
                throw new InvalidDataException($"Line {lineNumber}: output must be relative to the output directory.");
            var target = Path.GetFullPath(relative, root);
            if (!target.StartsWith(rootPrefix, comparison) ||
                !Path.GetExtension(target).Equals(EffectBinary.FileExtension, StringComparison.OrdinalIgnoreCase) ||
                !targets.Add(target))
                throw new InvalidDataException($"Line {lineNumber}: output escapes its directory, is not .lfxp, or duplicates an earlier output.");
            jobs.Add((source, target));
        }
        if (jobs.Count == 0) throw new InvalidDataException("The input list contains no projects.");
        var succeeded = 0;
        foreach (var job in jobs)
            if (await ConvertAsync(job.Source, job.Target, force, resolver)) succeeded++;
        Console.WriteLine($"Converted {succeeded}/{jobs.Count} projects; {jobs.Count - succeeded} failed.");
        return succeeded == jobs.Count ? 0 : 1;
    }

    private static async Task<bool> ConvertAsync(string input, string output, bool force, GroupCompilationResolver resolver,
        ExportOptions? export = null)
    {
        string? temporary = null;
        try
        {
            if (string.Equals(input, output, OperatingSystem.IsWindows()
                    ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal))
                throw new IOException("Input and output must be different files.");
            var pathComparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
            if (export is not null && (string.Equals(output, export.ResourceMap, pathComparison) ||
                string.Equals(output, export.Snapshot, pathComparison)))
                throw new IOException("Output must not overwrite the resource map or binding snapshot.");
            await using var stream = File.OpenRead(input);
            var project = await ProjectDocumentReader.LoadAsync(stream, withHistory: false);
            var graph = resolver.Resolve(project.Graph, input) with
            {
                ResourceIdentities = project.Graph.ResourceIdentities,
                TargetEngines = project.Graph.TargetEngines,
                SortGroups = project.Graph.SortGroups,
                LodLevels = project.Graph.LodLevels,
                AssetId = project.Graph.AssetId
            };
            foreach (var note in resolver.EffectNotes) Console.Error.WriteLine(note);
            // #146/#185: LOD presets come from the project settings when they are loaded; otherwise the saved copies.
            foreach (var note in DrawLevelsLowering.Notes(graph)) Console.Error.WriteLine(note);
            // #290: names the game cannot use, because they are not in the project's list.
            foreach (var note in GlobalGameIoLowering.Notes(graph)) Console.Error.WriteLine($"warning: {input}: {note}");
            // #391: never a reason to refuse the effect.
            foreach (var line in RendererReport.Of(graph)) Console.Error.WriteLine($"warning: {input}: {line.English}");
            // #356: as the editor says it beside the picture.
            foreach (var line in MaterialCostReport.Of(graph)) Console.Error.WriteLine($"warning: {input}: {line}");
            // #97: one package per target engine, <name>.<engine>.lfxp next to the requested output.
            // #244: an output named *.lfxbundle writes <name>.<engine>.lfxbundle (the effect and its soft libraries).
            if (export is null)
            {
                var bundle = output.EndsWith(EffectBundle.FileExtension, StringComparison.OrdinalIgnoreCase);
                var outputs = EnginePackageExport.Compile(graph,
                    EnginePackageExport.BaseName(bundle ? Path.ChangeExtension(output, EffectBinary.FileExtension) : output));
                if (PackageLoadCheck.TakeNote() is { } notChecked) Console.Error.WriteLine(notChecked);
                foreach (var large in outputs.SelectMany(package => package.LargeScopes).Distinct()) Console.Error.WriteLine($"warning: {input}: {large.Warning}");
                var folder = Path.GetDirectoryName(output)!;
                Directory.CreateDirectory(folder);
                foreach (var package in outputs)
                {
                    if (bundle)
                    {
                        var bundlePath = Path.Combine(folder, package.BundleFileName);
                        if (!force && File.Exists(bundlePath)) throw new IOException($"Output already exists: {bundlePath}");
                        await File.WriteAllBytesAsync(bundlePath, package.BundleBytes());
                        Console.WriteLine($"{input} -> {bundlePath}");
                        continue;
                    }
                    var path = Path.Combine(folder, package.FileName);
                    if (!force && File.Exists(path)) throw new IOException($"Output already exists: {path}");
                    temporary = Path.Combine(folder, $".liberafx-{Guid.NewGuid():N}.tmp");
                    await File.WriteAllBytesAsync(temporary, package.Bytes);
                    File.Move(temporary, path, force);
                    temporary = null;
                    Console.WriteLine($"{input} -> {path}");
                    // #215/#244: soft Point Set libraries, each its own .lfxpts file beside the package.
                    foreach (var library in package.Libraries)
                    {
                        var libraryPath = Path.Combine(folder, library.FileName);
                        await File.WriteAllBytesAsync(libraryPath, library.Bytes);
                        Console.WriteLine($"{input} -> {libraryPath}");
                    }
                }
                return true;
            }
            byte[] bytes;
            var map = project.Graph.ResourceIdentities;
            if (export.ResourceMap is { } resourceMapPath)
            {
                using var mapStream = File.OpenRead(resourceMapPath);
                var supplied = ResourceIdentityStore.Read(mapStream);
                if (map is not null && !ResourceIdentityStore.ContentEquals(map, supplied))
                    throw new InvalidDataException("The external resource map conflicts with the identity document saved in the project.");
                map = supplied;
            }
            if (map is null)
                throw new InvalidDataException("The project has no registered resource identity document; register explicit IDs and project bindings in the editor or supply --resource-map.");
            using var snapshotStream = File.OpenRead(export.Snapshot);
            var probe = ResourceIdentitySnapshotProbe.Read(snapshotStream);
            bytes = output.EndsWith(EffectBinary.FileExtension, StringComparison.OrdinalIgnoreCase)
                ? ResourceIdentityExport.CompileMappedBinary(graph, map, export.Project, probe)
                : ResourceIdentityExport.CreateManifest(graph, map, export.Project, probe, refuseGpuParticles: true);
            if (output.EndsWith(EffectBinary.FileExtension, StringComparison.OrdinalIgnoreCase))
            {
                PackageLoadCheck.Require(bytes, Path.GetFileNameWithoutExtension(output), export.Project.Engine);
                foreach (var large in GpuMemoryCheck.Require(bytes, SpawnableGroupPackageBinary.Deserialize(bytes), Path.GetFileNameWithoutExtension(output)))
                    Console.Error.WriteLine($"warning: {input}: {large.Warning}");
                if (PackageLoadCheck.TakeNote() is { } notChecked) Console.Error.WriteLine(notChecked);
            }
            var directory = Path.GetDirectoryName(output)!;
            Directory.CreateDirectory(directory);
            if (!force && File.Exists(output)) throw new IOException($"Output already exists: {output}");
            temporary = Path.Combine(directory, $".liberafx-{Guid.NewGuid():N}.tmp");
            await File.WriteAllBytesAsync(temporary, bytes);
            File.Move(temporary, output, force);
            temporary = null;
            Console.WriteLine($"{input} -> {output}");
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or InvalidDataException or
                                   System.Text.Json.JsonException or InvalidOperationException)
        {
            Console.Error.WriteLine($"{input}: {ex.Message}");
            return false;
        }
        finally
        {
            if (temporary is not null)
            {
                try { File.Delete(temporary); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { }
            }
        }
    }
}
