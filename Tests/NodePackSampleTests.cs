using System.Diagnostics;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;

/// <summary>
/// #329: the sample project with nodes of its own (Samples/NodePack.Studio). A copy of it goes through the steps of the page
/// docs/site/node-packs.md on the command line, and what the page shows is what the sample has.
/// </summary>
internal static class NodePackSampleTests
{
    private const string Pack = "studio.nodes.fx/";

    public static void Run()
    {
        var repository = GodotPackagePreviewTests.FindRepositoryRoot();
        var root = Path.Combine(AppDataDirectory.Root, "node-pack-sample", Guid.NewGuid().ToString("N")[..8]);
        var sample = Copy(Path.Combine(repository, "Samples", "NodePack.Studio"), Path.Combine(root, "NodePack.Studio"));
        var shipped = Path.Combine(AppContext.BaseDirectory, "Samples", "NodePack.Studio");
        string[] Files(string folder) => [.. Directory.GetFiles(folder, "*", SearchOption.AllDirectories).Select(file => Path.GetRelativePath(folder, file)).Order(StringComparer.Ordinal)];
        Require(Files(shipped).SequenceEqual(Files(sample)), "The editor ships the whole sample: " + string.Join(", ", Files(shipped)));

        // The page's steps, in its words.
        string settings = Path.Combine(sample, "project.lfxsettings"), nodes = Path.Combine(sample, "nodes"), output = Path.Combine(root, "out");
        Converter(0, "batch", Path.Combine(sample, "effects"), output, "--nodes", nodes, "--project", settings);
        Require(Operators(output, "Pulse") is var pulse && pulse.Contains("libera.nodes.gpu/Sin") && !pulse.Any(name => name.StartsWith(Pack, StringComparison.Ordinal)),
            "Pulse is made of built-in operators, so it needs nothing in the game: " + string.Join(", ", pulse));
        var wobble = Operators(output, "Wobble").Where(name => name.StartsWith(Pack, StringComparison.Ordinal)).ToArray();
        Require(wobble.SequenceEqual([Pack + "Wobble"]), "Wobble calls the shader function only: " + string.Join(", ", wobble));
        foreach (var (engine, folder, file) in new[] { ("godot", "godot", "libera-interpreter.lfxshaders"), ("unity", "Assets/Resources", "LiberaProjectShaders.bytes") })
        {
            Converter(0, "shaders", "--project", settings, "--nodes", nodes, "--engine", engine, "--outdir", Path.Combine(root, folder));
            Require(File.ReadAllText(Path.Combine(root, folder, file)).Contains("Wobble", StringComparison.Ordinal), $"{engine}: the list names the function's node");
        }
        Require(Converter(1, "batch", Path.Combine(sample, "effects"), Path.Combine(root, "without"), "--project", settings).Contains("Pulse", StringComparison.Ordinal),
            "Without --nodes the message names the missing node");

        Pages(repository, sample);
        Console.WriteLine("The sample node pack: shipped, converted and its shaders written by the page's steps, and shown by the page.");
    }

    // What a page shows of the pack must be in the sample's files, but for spaces and line ends: a reader copies one and compares it with the other.
    private static void Pages(string repository, string sample)
    {
        static string Plain(string text) => string.Concat(text.Where(letter => !char.IsWhiteSpace(letter)));
        var files = string.Concat(Directory.GetFiles(sample, "*", SearchOption.AllDirectories).Where(file => !file.EndsWith(".lfxproj", StringComparison.Ordinal)).Select(file => Plain(File.ReadAllText(file))));
        foreach (var page in new[] { "docs/site/node-packs.md", "docs/site/ja/node-packs.md" })
        {
            var text = File.ReadAllText(Path.Combine(repository, page));
            foreach (var shown in new[] { "\"graph\": \"0.5 + 0.5 * sin(time)\"", "\"graph\": \"0.5 + 0.5 * sin(time)\", \"cpu\": \"graph\"", "\"lsl\": \"StudioWobble\"", "float StudioWobble(float time, float speed)" })
            {
                Require(text.Contains(shown, StringComparison.Ordinal), $"{page} shows {shown}");
                Require(files.Contains(Plain(shown), StringComparison.Ordinal), $"The sample has what {page} shows: {shown}");
            }
        }
    }

    internal static GraphSnapshot Load(byte[] file) => new ProjectFileService().LoadAsync(new MemoryStream(file)).GetAwaiter().GetResult().Graph;

    internal static HashSet<string> Operators(string folder, string effect)
    {
        var package = SpawnableGroupPackageBinary.Deserialize(File.ReadAllBytes(Path.Combine(folder, effect + ".godot.lfxp")));
        using var programs = JsonDocument.Parse(package.RootGpuPrograms);
        return [.. programs.RootElement.GetProperty("programs").EnumerateArray()
            .SelectMany(program => program.GetProperty("delivery").GetProperty("registerKernels").EnumerateArray())
            .SelectMany(kernel => kernel.GetProperty("operators").EnumerateArray()).Select(item => item.GetProperty("name").GetString()!)];
    }

    internal static string Converter(int exitCode, params string[] arguments)
    {
        using var process = Process.Start(new ProcessStartInfo(TestEnvironment.ConverterExecutable(), arguments) { RedirectStandardError = true, RedirectStandardOutput = true })!;
        var printed = process.StandardOutput.ReadToEndAsync();
        var error = process.StandardError.ReadToEnd();
        process.WaitForExit();
        Require(process.ExitCode == exitCode, $"{string.Join(' ', arguments)} ended with {process.ExitCode}: {printed.Result}{error}");
        return printed.Result + error;
    }

    internal static string Copy(string from, string to)
    {
        foreach (var file in Directory.GetFiles(from, "*", SearchOption.AllDirectories))
        {
            var target = Path.Combine(to, Path.GetRelativePath(from, file));
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(file, target);
        }
        return to;
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
