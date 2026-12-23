using System.Security.Cryptography;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;

/// <summary>
/// The pixel program of every Procedural Texture and Material in the samples, past assets and modules, byte for byte as recorded
/// (Tests/Fixtures/Procedural/PixelPrograms.json: the row form of #356, whose pictures were compared with those of the form
/// before it). And #192: the geometry plan of every Procedural Model in the same files (GeometryPlans.json, recorded at
/// fd777e8c6), as it was before that recipe became a graph; later files as they were when they came. If a change is meant, compare
/// the pictures, then record again: --procedural-program-fixture or --geometry-plan-fixture with the file's path. A new sample or
/// past asset needs its entries too: a program without one fails.
/// </summary>
internal static class ProceduralProgramBytesTests
{
    private sealed record Entry(string File, Guid Node, string Kind, string Program);

    private sealed record Record(SortedDictionary<string, string> Programs, Entry[] Nodes);

    private static readonly JsonSerializerOptions Options = new(JsonSerializerDefaults.Web) { WriteIndented = true };

    public static void Run()
    {
        Run(models: false, null);
        Run(models: true, null);
    }

    public static void Run(bool models, string? recordTo)
    {
        var root = RepositoryRoot();
        var actual = Compile(root, models);
        if (recordTo is not null)
        {
            File.WriteAllText(recordTo, JsonSerializer.Serialize(actual, Options).ReplaceLineEndings("\n") + "\n");
            Console.WriteLine($"Recorded {actual.Nodes.Length} programs, {actual.Programs.Count} different.");
            return;
        }
        var expected = JsonSerializer.Deserialize<Record>(File.ReadAllText(
            Path.Combine(root, "Tests", "Fixtures", "Procedural", models ? "GeometryPlans.json" : "PixelPrograms.json")), Options)!;
        var found = actual.Nodes.ToDictionary(entry => (entry.File, entry.Node));
        var failures = new List<string>();
        foreach (var entry in expected.Nodes)
        {
            if (!found.TryGetValue((entry.File, entry.Node), out var now)) failures.Add($"{entry.File} {entry.Node:D}: missing");
            else if (now.Kind != entry.Kind) failures.Add($"{entry.File} {entry.Node:D}: was a {entry.Kind}");
            else if (now.Program != entry.Program) failures.Add($"{entry.File} {entry.Node:D}: program changed");
        }
        var recorded = expected.Nodes.Select(entry => (entry.File, entry.Node)).ToHashSet();
        failures.AddRange(actual.Nodes.Where(entry => !recorded.Contains((entry.File, entry.Node)))
            .Select(entry => $"{entry.File} {entry.Node:D}: not recorded (add it with {(models ? "--geometry-plan-fixture" : "--procedural-program-fixture")} <path of the record>)"));
        if (failures.Count > 0)
            throw new InvalidOperationException($"{failures.Count} procedural programs differ from the record:\n  " + string.Join("\n  ", failures));
        Console.WriteLine($"Procedural program bytes passed: {expected.Nodes.Length} {(models ? "models" : "textures and materials")} have the recorded bytes.");
    }

    private static Record Compile(string root, bool models)
    {
        var programs = new SortedDictionary<string, string>(StringComparer.Ordinal);
        var entries = new List<Entry>();
        foreach (var path in new[] { Path.Combine(root, "Editor", "Assets", "Samples"), Path.Combine(root, "Tests", "PastAssets") }
            .SelectMany(folder => Directory.GetFiles(folder, "*" + ProjectFileService.FileExtension, SearchOption.AllDirectories))
            .Concat(Directory.GetFiles(Path.Combine(root, "Editor", "Assets", "Modules"), "*.lfxgroup"))
            .Order(StringComparer.Ordinal))
        {
            var file = Path.GetRelativePath(root, path).Replace('\\', '/');
            using var stream = new MemoryStream(File.ReadAllBytes(path));
            Visit(path.EndsWith(".lfxgroup", StringComparison.Ordinal) ? GroupAssetLibrary.ReadAsset(stream).Graph
                : ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph);

            void Visit(GraphSnapshot graph)
            {
                var incoming = graph.Connections.ToLookup(edge => edge.TargetNodeId);
                foreach (var node in graph.Nodes)
                {
                    if (ProceduralResourceSchema.Name(node.Kind) is { } kind && kind == "ProceduralModel" == models)
                    {
                        var recipe = ProceduralResourceSchema.ReadEffective(node);
                        var program = models ? Convert.ToBase64String(ProceduralDefinitionWriter.EncodeModel(recipe, node, incoming))
                            : ProceduralDefinitionWriter.Encode(kind, ProceduralPixelCompilation.Compile(recipe), node, incoming);
                        var key = Convert.ToHexString(SHA256.HashData(Convert.FromBase64String(program)), 0, 8).ToLowerInvariant();
                        programs[key] = program;
                        entries.Add(new(file, node.Id, kind, key));
                    }
                    if (node.ChildGraph is { } child) Visit(child);
                }
            }
        }
        return new(programs, entries.ToArray());
    }

    private static string RepositoryRoot()
    {
        for (var directory = new DirectoryInfo(Environment.CurrentDirectory); directory is not null; directory = directory.Parent)
            if (Directory.Exists(Path.Combine(directory.FullName, "Tests", "PastAssets")) &&
                Directory.Exists(Path.Combine(directory.FullName, "Editor", "Assets", "Samples"))) return directory.FullName;
        throw new InvalidOperationException("Run from the repository: Editor/Assets/Samples and Tests/PastAssets were not found.");
    }
}
