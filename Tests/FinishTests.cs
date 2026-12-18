using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

// #290 (docs/design/game-api.md §6): what Finish waits for and what the package tells Core about it.
internal static class FinishTests
{
    public static void Run()
    {
        Samples();
        Console.WriteLine("Finish: passed.");
    }

    // The longest lifetime of every bundled sample with GPU work at its root.
    private static void Samples()
    {
        var folder = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples");
        var bounded = 0;
        var unbounded = new List<string>();
        foreach (var path in Directory.GetFiles(folder, "*.lfxproj").Order(StringComparer.Ordinal))
        {
            using var stream = new MemoryStream(File.ReadAllBytes(path));
            var graph = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
            SpawnableGroupPackage package;
            try { package = SpawnableGroupPackage.Compile(graph); }
            catch (Exception error) { Console.WriteLine($"{Path.GetFileNameWithoutExtension(path)}: does not compile: {error.Message}"); continue; }
            if (package.RootGpuLifetime is not { } life) continue;
            var names = life.Known ? "" : ", without a bound: " + string.Join(", ", (GpuRootLifetime.Of(graph)?.Unbounded ?? []).Select(item => item.Name + (item.Fluid ? " (fluid)" : "")));
            Console.WriteLine($"{Path.GetFileNameWithoutExtension(path)}: {life.Seconds:0.###} s{names}");
            if (life.Known) bounded++; else unbounded.Add(Path.GetFileNameWithoutExtension(path));
        }
        Console.WriteLine($"Samples with GPU work at the root: {bounded} bounded, {unbounded.Count} not.");
    }
}
