using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

/// <summary>
/// #117 stage 4: past assets. Every folder under Tests/PastAssets holds one project file frozen as it was saved
/// (asset.json says where from and when) and expected.json, the summary the current build must reproduce: load
/// problems (none), compile result, package structure and the CPU particle state at fixed times when the native
/// preview runtime is stepped from zero with fixed 1/60 s steps (time and determinism contract, promises 1 and 2).
/// What is and is not comparable: docs/design/past-assets.md.
/// </summary>
internal static class PastAssetTests
{
    public const double Step = 1.0 / 60.0;
    /// <summary>In asset.json: the shared names that the effect reads, as the team's project had them (#471).</summary>
    public const string SharedNames = "sharedPointNames";
    public static readonly int[] CheckpointFrames = [30, 60, 120, 180];

    public static void Run(string? folder, bool update)
    {
        var root = Resolve(folder, update);
        if (!update) PastFluidFormTests.Run();
        var assets = Directory.GetDirectories(root).OrderBy(path => path, StringComparer.Ordinal).ToArray();
        if (assets.Length == 0) throw new InvalidOperationException($"No past assets under {root}.");
        var actualRoot = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "past-assets");
        Directory.CreateDirectory(actualRoot);
        using var groups = new GroupAssetCatalog(new TeamProfilesService(Path.Combine(actualRoot, "profiles.json")));
        using var native = new Native();
        var failures = new List<string>();
        var changed = 0;
        if (!update && Path.Combine(root, "..", "..", "Editor", "Assets", "Samples") is var samples && Directory.Exists(samples))
            PastAssetFreeze.Verify(samples, directory => HardFailures(Summarize(Directory.GetFiles(directory, "*" + ProjectFileService.FileExtension).Single(), groups, native)));
        foreach (var directory in assets)
        {
            var name = Path.GetFileName(directory);
            var project = Directory.GetFiles(directory, "*" + ProjectFileService.FileExtension).SingleOrDefault()
                ?? throw new InvalidDataException($"{name}: the folder needs exactly one {ProjectFileService.FileExtension} file.");
            var actual = Summarize(project, groups, native);
            var text = actual.ToJsonString(new JsonSerializerOptions { WriteIndented = true }) + "\n";
            File.WriteAllText(Path.Combine(actualRoot, name + ".actual.json"), text);
            // Load problems and compile failures are never recorded as expected: a past asset must open and compile.
            var hard = HardFailures(actual);
            if (hard.Count > 0) failures.Add($"{name}: " + string.Join("; ", hard));
            var expectedPath = Path.Combine(directory, "expected.json");
            var expected = File.Exists(expectedPath) ? JsonNode.Parse(File.ReadAllText(expectedPath)) as JsonObject : null;
            var diff = expected is null ? ["(no expected.json)"] : Diff(expected, actual);
            var info = expected is null ? [] : InfoChanges(expected, actual);
            if (update)
            {
                if (hard.Count > 0) continue;
                if (diff.Count > 0 || info.Count > 0)
                {
                    File.WriteAllText(expectedPath, text);
                    changed++;
                    Console.WriteLine($"{name}: expected.json rewritten ({diff.Count} compared and {info.Count} info changes).");
                }
                continue;
            }
            foreach (var line in info) Console.WriteLine($"{name}: info only, not compared: {line}");
            if (diff.Count == 0) { Console.WriteLine($"{name}: matches."); continue; }
            Console.WriteLine($"{name}: {diff.Count} difference(s) from expected.json (- expected, + actual):");
            foreach (var line in diff) Console.WriteLine("    " + line);
            failures.Add($"{name}: {diff.Count} difference(s)");
        }
        if (failures.Count > 0)
            throw new InvalidOperationException("Past assets failed:\n  " + string.Join("\n  ", failures) +
                $"\nActual summaries: {actualRoot}. If a change is intended, run --past-assets-update (docs/design/past-assets.md).");
        Console.WriteLine(update
            ? $"Past assets updated: {changed} of {assets.Length} expected.json files rewritten."
            : $"Past assets passed: {assets.Length} assets.");
    }

    /// <summary>Tests/PastAssets: the argument, LIBERAFX_PAST_ASSETS, the nearest one above the working folder,
    /// or (read only) the copy next to the test binary.</summary>
    internal static string Resolve(string? folder, bool update)
    {
        if (folder is { Length: > 0 }) return Path.GetFullPath(folder);
        if (Environment.GetEnvironmentVariable("LIBERAFX_PAST_ASSETS") is { Length: > 0 } variable) return Path.GetFullPath(variable);
        for (var directory = new DirectoryInfo(Environment.CurrentDirectory); directory is not null; directory = directory.Parent)
        {
            var candidate = Path.Combine(directory.FullName, "Tests", "PastAssets");
            if (Directory.Exists(candidate)) return candidate;
        }
        var copy = Path.Combine(AppContext.BaseDirectory, "PastAssets");
        if (!update && Directory.Exists(copy)) return copy;
        throw new InvalidOperationException("Tests/PastAssets was not found; pass its folder or run from the repository.");
    }

    private static JsonObject Summarize(string projectPath, GroupAssetCatalog groups, Native native)
    {
        var summary = new JsonObject { ["asset"] = Path.GetFileNameWithoutExtension(projectPath) };
        var about = JsonNode.Parse(File.ReadAllText(Path.Combine(Path.GetDirectoryName(projectPath)!, "asset.json")))!;
        SharedPointNames.Current = about[SharedNames] is { } names ? SharedPointNames.Parse(names.ToJsonString()) : [];
        var problems = new JsonArray();
        var load = new JsonObject { ["problems"] = problems };
        summary["load"] = load;
        LiberaFx.Models.Project.LoadedLiberaFxProject project;
        try
        {
            // A memory stream completes synchronously: no wait on the UI synchronization context.
            using var stream = new MemoryStream(File.ReadAllBytes(projectPath));
            project = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult();
        }
        catch (Exception ex) when (ex is InvalidDataException or JsonException or ArgumentException or InvalidOperationException)
        {
            problems.Add("Not loaded: " + ex.Message);
            return summary;
        }
        foreach (var issue in ProjectDependencyCollector.Check(project.Dependencies, id =>
                 {
                     try { return groups.Load(id).Revision; }
                     catch (Exception ex) when (ex is IOException or InvalidDataException or KeyNotFoundException or InvalidOperationException) { return null; }
                 }))
            problems.Add(issue);
        foreach (var node in UnknownNodes.Find(project.Graph))
            problems.Add($"Unknown node {node.Name} ({node.Kind}).");
        var (nodes, edges) = Count(project.Graph);
        load["nodes"] = nodes;
        load["connections"] = edges;
        load["historyEntries"] = project.History?.Entries.Count ?? 0;
        // The suite plays no GPU particle, so what gives birth to them is compared here.
        if (GpuBirths(project.Graph) is { Count: > 0 } births) load["gpuBirths"] = births;

        // An Effect node saves only the link to its effect's file (the folder "Effects" of the asset).
        var graph = EffectNodeAssets.Expand(project.Graph, projectPath, project.Graph.AssetId, new EffectNodeAssets.EffectFiles(), out var notes);
        foreach (var note in notes) problems.Add(note);
        SpawnableGroupPackage package;
        byte[] bytes;
        try
        {
            RenderTargets.ResetCurrent();
            package = SpawnableGroupPackage.Compile(graph);
            bytes = SpawnableGroupPackageBinary.Serialize(package);
        }
        catch (Exception ex) when (ex is not OutOfMemoryException)
        {
            summary["compile"] = new JsonObject { ["ok"] = false, ["error"] = ex.Message.Split('\n')[0] };
            return summary;
        }
        summary["compile"] = new JsonObject
        {
            ["ok"] = true,
            ["templates"] = package.Templates.Count,
            ["cpuSystems"] = Systems(graph).Sum(scope => scope.Value.Count),
            ["gpuContainers"] = package.RootGpuContainers.Count + package.Templates.Sum(template => template.GpuContainers.Count),
            ["gameIoPorts"] = package.GameIoPorts.Count,
            ["warmupTime"] = package.WarmupTime,
            ["render"] = RenderShape(package)
        };
        summary["info"] = new JsonObject
        {
            ["packageBytes"] = bytes.Length,
            ["packageSha256"] = Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant()
        };
        summary["play"] = native.Play(graph, package, bytes);
        return summary;
    }

    internal static JsonArray GpuBirths(GraphSnapshot graph)
    {
        var result = new JsonArray();
        void Visit(GraphSnapshot scope)
        {
            foreach (var node in scope.Nodes)
            {
                // A card that the conversion refuses is a GpuParticle still.
                var old = node.Kind == GpuParticleEditorService.Kind;
                if (old || CpuParticleSchema.IsContainer(node.Kind) && RunsOnSetting.OnGpu(node))
                {
                    double Value(string id, double usual) => node.Parameters?.FirstOrDefault(item => item.Id == id)?.Value is { } value
                        ? value.ValueKind is JsonValueKind.True or JsonValueKind.False ? value.GetBoolean() ? 1 : 0 : value.GetDouble() : usual;
                    JsonArray Of(string kind, string id) => new([.. (ParticleEmission.Stage(node.ChildGraph)?.ChildGraph?.Nodes ?? [])
                        .Where(item => CpuParticleSchema.Name(item.Kind) == kind)
                        .Select(item => JsonValue.Create(item.Parameters?.FirstOrDefault(value => value.Id == id)?.Value.GetDouble() ?? 0))]);
                    var program = old ? GpuParticleEditorService.ReadState(node).Program : null;
                    result.Add(new JsonObject
                    {
                        ["name"] = node.Name,
                        ["rates"] = Of("EmitterRate", "rate"),
                        ["bursts"] = Of("EmissionBurst", "value"),
                        ["capacity"] = program?.Capacity ?? Value("capacity", 1024),
                        ["seed"] = program is null ? Value("seed", 1) : program.Seed ?? 1,
                        ["seedFrom"] = Value("seedFrom", 0),
                        ["spreadBirths"] = Value("spreadBirths", 1),
                        ["whenLifeEnds"] = Value("whenLifeEnds", 0),
                        ["ageStopsAt"] = Value("ageStopsAt", 1)
                    });
                }
                if (node.ChildGraph is { } child) Visit(child);
            }
        }
        Visit(graph);
        return result;
    }

    private static (int Nodes, int Connections) Count(GraphSnapshot graph)
    {
        var nodes = graph.Nodes.Count;
        var edges = graph.Connections.Count;
        // #114: the image nodes of a Procedural Texture or Material were a list in one parameter when the assets were made;
        // they are not counted, so the numbers still mean what they meant.
        foreach (var child in graph.Nodes.Where(node => !ProceduralGraph.IsOwner(node.Kind)).Select(node => node.ChildGraph).OfType<GraphSnapshot>())
        {
            var (n, e) = Count(child);
            nodes += n;
            edges += e;
        }
        return (nodes, edges);
    }

    /// <summary>CPU particle systems per scope: Guid.Empty is the effect root, other keys are Spawnable containers.</summary>
    internal static Dictionary<Guid, List<GraphNodeSnapshot>> Systems(GraphSnapshot graph)
    {
        var result = new Dictionary<Guid, List<GraphNodeSnapshot>>();
        void Visit(GraphSnapshot scope, Guid owner)
        {
            foreach (var node in scope.Nodes)
            {
                if (CpuParticleSchema.IsContainer(node.Kind) && !RunsOnSetting.OnGpu(node))
                {
                    if (!result.TryGetValue(owner, out var list)) result[owner] = list = [];
                    list.Add(node);
                }
                if (node.ChildGraph is { } child) Visit(child, node.Kind == GraphNodeKind.SpawnableGroup ? node.Id : owner);
            }
        }
        Visit(graph, Guid.Empty);
        return result;
    }

    // Lengths of the non-empty arrays of the root and template render configurations (draw lists, sort groups...).
    private static JsonObject RenderShape(SpawnableGroupPackage package)
    {
        var shape = new SortedDictionary<string, int>(StringComparer.Ordinal);
        foreach (var configuration in package.Templates.Select(template => template.RenderConfiguration).Prepend(package.RootRenderConfiguration))
        {
            if (configuration.Length == 0) continue;
            using var document = JsonDocument.Parse(configuration);
            if (document.RootElement.ValueKind != JsonValueKind.Object) continue;
            foreach (var property in document.RootElement.EnumerateObject())
                if (property.Value.ValueKind == JsonValueKind.Array && property.Value.GetArrayLength() > 0)
                    shape[property.Name] = shape.GetValueOrDefault(property.Name) + property.Value.GetArrayLength();
        }
        var result = new JsonObject();
        foreach (var (key, value) in shape) result[key] = value;
        return result;
    }

    private static List<string> HardFailures(JsonObject actual)
    {
        var result = actual["load"]!["problems"]!.AsArray().Select(problem => "load problem: " + problem).ToList();
        if (actual["compile"] is JsonObject compile && !(bool)compile["ok"]!) result.Add("compile failed: " + compile["error"]);
        return result;
    }

    // ---- Comparison -------------------------------------------------------------------------------------------------

    /// <summary>Readable differences of every compared value ("info" is not compared). Counts and text must match;
    /// positions may differ by 1e-3 + 1e-4 x |expected|.</summary>
    internal static List<string> Diff(JsonObject expected, JsonObject actual)
    {
        var left = Flatten(expected);
        var right = Flatten(actual);
        var lines = new List<string>();
        foreach (var (path, value) in left)
        {
            if (!right.TryGetValue(path, out var other)) lines.Add($"- {path} = {value}");
            else if (!Same(path, value, other)) lines.Add($"~ {path}: - {value}  + {other}");
        }
        lines.AddRange(right.Where(pair => !left.ContainsKey(pair.Key)).Select(pair => $"+ {pair.Key} = {pair.Value}"));
        return lines;
    }

    private static List<string> InfoChanges(JsonObject expected, JsonObject actual)
    {
        var left = expected["info"] is JsonObject a ? Flatten(a, "info") : [];
        var right = actual["info"] is JsonObject b ? Flatten(b, "info") : [];
        return left.Keys.Union(right.Keys).Where(key => left.GetValueOrDefault(key) != right.GetValueOrDefault(key))
            .Select(key => $"{key}: {left.GetValueOrDefault(key) ?? "(none)"} -> {right.GetValueOrDefault(key) ?? "(none)"}").ToList();
    }

    // Positions (min / max / mean) get the tolerance; counts, flags, names and structure are exact.
    private static bool Same(string path, string expected, string actual)
    {
        if (expected == actual) return true;
        if (!(path.Contains(".min[") || path.Contains(".max[") || path.Contains(".mean["))) return false;
        return double.TryParse(expected, System.Globalization.CultureInfo.InvariantCulture, out var a) &&
            double.TryParse(actual, System.Globalization.CultureInfo.InvariantCulture, out var b) &&
            Math.Abs(a - b) <= 1e-3 + 1e-4 * Math.Abs(a);
    }

    private static Dictionary<string, string> Flatten(JsonNode? node, string path = "")
    {
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        void Visit(JsonNode? value, string at)
        {
            switch (value)
            {
                case JsonObject obj:
                    foreach (var (key, child) in obj)
                        if (!(at.Length == 0 && key == "info")) Visit(child, at.Length == 0 ? key : at + "." + key);
                    break;
                case JsonArray array:
                    // Arrays of objects with a "scope" / "system" / "time" label are keyed by it, so an added item
                    // reads as one added entry, not as every later item shifting by one.
                    for (var index = 0; index < array.Count; index++)
                        Visit(array[index], $"{at}[{Label(array[index]) ?? index.ToString()}]");
                    if (array.Count == 0) result[at] = "[]";
                    break;
                default:
                    result[at] = value?.ToJsonString() ?? "null";
                    break;
            }
        }
        Visit(node, path);
        return result;
    }

    private static string? Label(JsonNode? node) => node is JsonObject obj
        ? obj["time"]?.ToJsonString() is { } time ? "t=" + time
        : obj["scope"] is { } scope && obj["system"] is { } system ? $"{scope.GetValue<string>()}/{system.GetValue<string>()}"
        : obj["container"]?.GetValue<string>()
        : null;

    // ---- Native stepping --------------------------------------------------------------------------------------------

    internal sealed class Native : IDisposable
    {
        private readonly IntPtr _library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        private readonly Dictionary<string, Delegate> _functions = [];
        private T Fn<T>(string name) where T : Delegate
        {
            if (!_functions.TryGetValue(name, out var value))
                _functions[name] = value = Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(_library, name));
            return (T)value;
        }

        /// <summary>
        /// Plays the package from zero: advance(0, 0), the authored warmup in its own chunks, then frames of exactly
        /// 1/60 s (time = warmup end + frame / 60). No signals, Game I/O values, engine meshes, scene depth or field
        /// sources are supplied. At each checkpoint: live Spawnable instances and each CPU system's particles.
        /// </summary>
        public JsonObject Play(GraphSnapshot graph, SpawnableGroupPackage package, byte[] bytes)
        {
            var systems = Systems(graph);
            _twins = Twins(graph);
            var names = new Dictionary<Guid, string>();
            void Name(GraphSnapshot scope)
            {
                foreach (var node in scope.Nodes)
                {
                    if (node.Kind == GraphNodeKind.SpawnableGroup) names[node.Id] = node.Name;
                    if (node.ChildGraph is { } child) Name(child);
                }
            }
            Name(graph);
            var instances = new SortedSet<(Guid Container, ulong Instance)>();
            Check(Fn<Create>("libera_spawnable_host_create")(bytes, (ulong)bytes.Length, 32, 64 * 1024 * 1024, 4096, 10000, out var host), "create");
            var play = new JsonObject { ["step"] = "1/60", ["checkpoints"] = new JsonArray() };
            try
            {
                var status = Advance(host, 0, 0, instances);
                for (var frame = 1; status == 0 && frame <= CheckpointFrames[^1]; frame++)
                {
                    status = Advance(host, frame * Step, Step, instances);
                    if (status == 0 && CheckpointFrames.Contains(frame))
                        play["checkpoints"]!.AsArray().Add(Checkpoint(host, frame, systems, names, instances));
                }
                if (status != 0) play["advanceFailure"] = status;
            }
            finally { Check(Fn<Release>("libera_spawnable_host_release")(host), "release"); }
            return play;
        }

        private int Advance(ulong host, double time, double delta, SortedSet<(Guid, ulong)> instances)
        {
            for (var attempt = 0; attempt < 64; attempt++)
            {
                var result = Fn<AdvanceHost>("libera_spawnable_host_advance")(host, time, delta);
                Drain(host, instances);
                if (result != 6) return result;
            }
            return 6;
        }

        // Same instance bookkeeping as the editor's native preview session (EditorNativeHostSession.Drain).
        private void Drain(ulong host, SortedSet<(Guid, ulong)> instances)
        {
            while (true)
            {
                Check(Fn<NextEvent>("libera_spawnable_host_next_event")(host, out var item, out var has), "next event");
                if (has == 0) break;
                var container = new Guid(item.Container, bigEndian: true);
                if (item.Kind == 1) instances.Add((container, item.Instance));
                else if (item.Kind is 2 or 3 || (item.Kind == 5 && item.Instance != 0)) instances.Remove((container, item.Instance));
                else if (item.Kind == 5 && container == Guid.Empty && item.Instance == 0) instances.Clear();
            }
            while (true)
            {
                Check(Fn<NextGameEvent>("libera_spawnable_host_next_game_io_event")(host, out _, out var has), "next Game I/O event");
                if (has == 0) break;
            }
        }

        private JsonObject Checkpoint(ulong host, int frame, Dictionary<Guid, List<GraphNodeSnapshot>> systems,
            Dictionary<Guid, string> names, SortedSet<(Guid Container, ulong Instance)> instances)
        {
            Check(Fn<Finished>("libera_spawnable_host_root_finished")(host, out var finished), "root finished");
            var checkpoint = new JsonObject { ["time"] = Math.Round(frame * Step, 4), ["rootFinished"] = finished != 0 };
            var live = new JsonArray();
            foreach (var group in instances.GroupBy(item => item.Container).OrderBy(group => names.GetValueOrDefault(group.Key, ""), StringComparer.Ordinal))
                live.Add(new JsonObject { ["container"] = names.GetValueOrDefault(group.Key, group.Key.ToString("D")), ["count"] = group.Count() });
            checkpoint["instances"] = live;
            var particles = new JsonArray();
            var scopes = new List<(string Label, Guid Container, ulong Instance)> { ("root", Guid.Empty, 0) };
            foreach (var group in instances.GroupBy(item => item.Container))
            {
                var ordinal = 0;
                foreach (var (container, instance) in group.OrderBy(item => item.Instance))
                    scopes.Add(($"{names.GetValueOrDefault(container, container.ToString("D"))}#{ordinal++}", container, instance));
            }
            foreach (var (label, container, instance) in scopes.OrderBy(scope => scope.Label, StringComparer.Ordinal))
                foreach (var system in systems.GetValueOrDefault(container, []).OrderBy(node => node.Name, StringComparer.Ordinal).ThenBy(node => node.Id))
                    particles.Add(Particles(host, label, container, instance, system));
            checkpoint["particles"] = particles;
            return checkpoint;
        }

        private const int InvalidHandle = 13;
        private ILookup<Guid, Guid> _twins = Array.Empty<Guid>().ToLookup(id => id);

        // Effect nodes that play the same file share one body in the package, and its systems have the ids of the first
        // node's copy. For each CPU system of a placed effect: the same system in the other copies.
        private static ILookup<Guid, Guid> Twins(GraphSnapshot graph)
        {
            var copies = new List<(string Effect, Guid[] Systems)>();
            void Visit(GraphSnapshot scope)
            {
                foreach (var node in scope.Nodes)
                {
                    if (node.ChildGraph is not { } child) continue;
                    if (EffectNodeSchema.Read(node) is { } link)
                        copies.Add((link.Path, [.. Systems(child).Values.SelectMany(list => list).Select(system => system.Id)]));
                    Visit(child);
                }
            }
            Visit(graph);
            return copies.GroupBy(copy => copy.Effect).SelectMany(same => same.SelectMany(copy => same.Where(other => other.Systems != copy.Systems)
                .SelectMany(other => copy.Systems.Zip(other.Systems)))).ToLookup(pair => pair.First, pair => pair.Second);
        }

        private JsonObject Particles(ulong host, string label, Guid container, ulong instance, GraphNodeSnapshot system)
        {
            var entry = new JsonObject { ["scope"] = label, ["system"] = system.Name };
            var containerId = Id(container);
            var systemId = Id(system.Id);
            var counts = Fn<ScopedCount>("libera_spawnable_host_scoped_cpu_particle_count");
            var status = counts(host, containerId, instance, systemId, out var count);
            foreach (var twin in _twins[system.Id].TakeWhile(_ => status == InvalidHandle))
                status = counts(host, containerId, instance, systemId = Id(twin), out count);
            if (status != 0) { entry["status"] = status; return entry; }
            entry["count"] = count;
            if (count == 0) return entry;
            var min = new[] { double.MaxValue, double.MaxValue, double.MaxValue };
            var max = new[] { double.MinValue, double.MinValue, double.MinValue };
            var sum = new double[3];
            var nonFinite = 0;
            for (uint index = 0; index < count; index++)
            {
                Check(Fn<ScopedAt>("libera_spawnable_host_scoped_cpu_particle_at")(host, containerId, instance, systemId, index, out var particle), "particle");
                if (!particle.Position.All(float.IsFinite)) { nonFinite++; continue; }
                for (var lane = 0; lane < 3; lane++)
                {
                    min[lane] = Math.Min(min[lane], particle.Position[lane]);
                    max[lane] = Math.Max(max[lane], particle.Position[lane]);
                    sum[lane] += particle.Position[lane];
                }
            }
            if (nonFinite > 0) entry["nonFinite"] = nonFinite;
            var finite = count - nonFinite;
            if (finite == 0) return entry;
            entry["min"] = Vector(min);
            entry["max"] = Vector(max);
            entry["mean"] = Vector(sum.Select(value => value / finite).ToArray());
            return entry;
        }

        // Rounded to 4 decimals (0.1 mm), enough to catch a behaviour change; -0 is written as 0.
        private static JsonArray Vector(double[] values) => new(values.Select(value =>
            (JsonNode?)JsonValue.Create(Math.Round(value, 4) + 0.0)).ToArray());

        private static byte[] Id(Guid id)
        {
            var bytes = new byte[16];
            if (id != Guid.Empty) id.TryWriteBytes(bytes, bigEndian: true, out _);
            return bytes;
        }

        public void Dispose() => NativeLibrary.Free(_library);
        private static void Check(int status, string step)
        {
            if (status != 0) throw new InvalidOperationException($"Native operation {step} failed: {status}");
        }

        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct HostEvent
        {
            public uint Kind, Reserved;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
            public ulong Instance;
            public double Time;
            public ulong Seed;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Signal;
        }
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct GameEvent
        {
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public byte[] Container;
            public ulong Instance;
            public uint Port;
            public byte Kind, Width, Color, Reserved;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 16)] public double[] Values;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public double[] Position;
            public uint Properties, Reserved2;
            public ulong Effect, InstanceNumber;
        }
        // LiberaCpuParticleSnapshot: id, float position[3], color[4], size[2], reserved (48 bytes).
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        private struct Snapshot
        {
            public ulong Id;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 3)] public float[] Position;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4)] public float[] Color;
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 2)] public float[] Size;
            public float Reserved;
        }
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Create(byte[] data, ulong bytes, uint active, ulong budget, uint events, uint instructions, out ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int AdvanceHost(ulong host, double time, double delta);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Finished(ulong host, out uint finished);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextEvent(ulong host, out HostEvent item, out uint has);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int NextGameEvent(ulong host, out GameEvent item, out uint has);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedCount(ulong host, byte[] container, ulong instance, byte[] system, out uint count);
        [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int ScopedAt(ulong host, byte[] container, ulong instance, byte[] system, uint index, out Snapshot particle);
    }
}
