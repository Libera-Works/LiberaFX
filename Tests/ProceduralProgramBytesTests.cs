using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;

/// <summary>
/// #114 (docs/design/procedural-nodes.md section 10): the pixel program of every Procedural Texture and Material in the
/// samples and the past assets, byte for byte as the compiler wrote it before the recipe became a graph
/// (Tests/Fixtures/Procedural/PixelPrograms.json, recorded at 3d57a5dd9). And #192: the geometry plan of every Procedural
/// Model in the same files (GeometryPlans.json, recorded at fd777e8c6), as it was before that recipe became a graph.
/// </summary>
internal static class ProceduralProgramBytesTests
{
    private sealed record Entry(string File, Guid Node, string Kind, string Program);

    private sealed record Record(SortedDictionary<string, string> Programs, Entry[] Nodes);

    /// <summary>
    /// Textures whose bytes may change once, because the old rows were not in the order the wires give; every pixel must
    /// stay the same. The logos: the mask rows were made before the colour rows that the Alpha Mask reads first.
    /// </summary>
    private static readonly HashSet<Guid> SamePixels =
    [
        new("45675a3e-f2fd-47ae-b499-1f5994f36977"), new("2d8314d3-d830-45b8-9a9f-e3db081648e2"), // CpuLogoMorph, logos A and B
        new("09789f3a-cb29-4868-a9fe-4facc6b3e148"), new("95b1543f-f815-4122-87f8-1f197761626c"), // GpuLogoMorph, logos A and B
        new("c2010000-0000-4000-8000-000000000001") // Sphere Glow: a seed and a value that its operators never read
    ];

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
        var pixels = 0;
        var glows = 0;
        foreach (var entry in expected.Nodes)
        {
            if (!found.TryGetValue((entry.File, entry.Node), out var now)) failures.Add($"{entry.File} {entry.Node:D}: missing");
            else if (now.Kind != entry.Kind) failures.Add($"{entry.File} {entry.Node:D}: was a {entry.Kind}");
            else if (now.Program == entry.Program) continue;
            else if (now.Kind == "ProceduralMaterial" && actual.Programs[now.Program] == Additive(expected.Programs[entry.Program])) glows++;
            else if (!SamePixels.Contains(entry.Node)) failures.Add($"{entry.File} {entry.Node:D}: program changed");
            else if (DifferentPixels(expected.Programs[entry.Program], actual.Programs[now.Program]) is var count and > 0)
                failures.Add($"{entry.File} {entry.Node:D}: {count} pixels changed");
            else pixels++;
        }
        if (failures.Count > 0)
            throw new InvalidOperationException($"{failures.Count} procedural programs differ from the record:\n  " + string.Join("\n  ", failures));
        Console.WriteLine($"Procedural program bytes passed: {expected.Nodes.Length - pixels - glows} {(models ? "models" : "textures and materials")} have the recorded bytes, {pixels} the recorded pixels, {glows} only became additive.");
    }

    /// <summary>
    /// The recorded material with Additive (header word 4) in place of Alpha: the cards' glow moved into the samples' and past
    /// assets' materials (#342). Every other byte is as recorded.
    /// </summary>
    private static string? Additive(string program)
    {
        var bytes = Convert.FromBase64String(program);
        if (BitConverter.ToUInt32(bytes, 16) != 0) return null;
        bytes[16] = 1;
        return Convert.ToBase64String(bytes);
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

    /// <summary>How many of the texture's own pixels differ in any bit of their four values (native evaluator).</summary>
    private static int DifferentPixels(string before, string after)
    {
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            var sample = Marshal.GetDelegateForFunctionPointer<Sample>(NativeLibrary.GetExport(library, "libera_procedural_pixel_sample"));
            var (left, size) = Pixels(sample, Convert.FromBase64String(before));
            var (right, other) = Pixels(sample, Convert.FromBase64String(after));
            if (size != other) return int.MaxValue;
            return Enumerable.Range(0, size * size).Count(pixel => !left.AsSpan(pixel * 16, 16).SequenceEqual(right.AsSpan(pixel * 16, 16)));
        }
        finally { NativeLibrary.Free(library); }
    }

    private static (byte[] Values, int Size) Pixels(Sample sample, byte[] definition)
    {
        var size = BitConverter.ToInt32(definition, 12);
        var count = BitConverter.ToUInt32(definition, 36);
        var values = new byte[size * size * 16];
        var rgba = new float[4];
        var memory = Marshal.AllocHGlobal(definition.Length);
        try
        {
            Marshal.Copy(definition, 0, memory, definition.Length);
            for (var pixel = 0; pixel < size * size; pixel++)
            {
                var result = sample(memory + 32, memory + 48, count, (pixel % size + .5f) / size, (pixel / size + .5f) / size, 0, 0, 0, rgba);
                if (result != 0) throw new InvalidDataException($"The native evaluator refused the program ({result}).");
                Buffer.BlockCopy(rgba, 0, values, pixel * 16, 16);
            }
            return (values, size);
        }
        finally { Marshal.FreeHGlobal(memory); }
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Sample(nint program, nint operations, uint count, float u, float v, double time,
        nint sampler, nint context, [Out] float[] rgba);

    private static string RepositoryRoot()
    {
        for (var directory = new DirectoryInfo(Environment.CurrentDirectory); directory is not null; directory = directory.Parent)
            if (Directory.Exists(Path.Combine(directory.FullName, "Tests", "PastAssets")) &&
                Directory.Exists(Path.Combine(directory.FullName, "Editor", "Assets", "Samples"))) return directory.FullName;
        throw new InvalidOperationException("Run from the repository: Editor/Assets/Samples and Tests/PastAssets were not found.");
    }
}
