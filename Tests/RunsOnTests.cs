using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

/// <summary>#562: --runs-on [part of a file name]. Every CPU Particle card of the tracked projects, one at a time, with Runs on = GPU.</summary>
internal static class RunsOnTests
{
    /// <summary>--runs-on-fixtures directory [part of a file name]: each effect twice, as it is and with one card on the GPU, for runs_on_smoke.gd.</summary>
    public static void WriteFixtures(string directory, string? only)
    {
        Directory.CreateDirectory(directory);
        Run(only, directory);
    }

    public static void Run(string? only, string? directory = null)
    {
        var written = 0;
        var root = GodotPackagePreviewTests.FindRepositoryRoot();
        var folders = directory is not null ? new[] { "Editor/Assets/Samples" } : new[] { "Editor/Assets/Samples", "Tests/PastAssets", "Samples", "Plugins/Godot/Tests", "Tools/FinishedGame" };
        var files = folders.SelectMany(folder => Directory.EnumerateFiles(Path.Combine(root, folder), "*.lfxproj", SearchOption.AllDirectories)).Order(StringComparer.Ordinal);
        var counts = new SortedDictionary<string, int>(StringComparer.Ordinal);
        foreach (var file in files)
        {
            var name = Path.GetRelativePath(root, file).Replace('\\', '/');
            if (only is not null && !name.Contains(only, StringComparison.OrdinalIgnoreCase)) continue;
            GraphSnapshot graph;
            try { using var stream = File.OpenRead(file); graph = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult().Graph; }
            catch (Exception error) { Console.WriteLine($"FILE\t{name}\t{error.Message}"); continue; }
            string? broken = null;
            byte[] bytes = [];
            try { bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph)); } catch (Exception error) when (error is not OutOfMemoryException) { broken = error.Message; }
            foreach (var id in Cards(graph).ToArray())
            {
                var (card, verdict) = (Switch(graph, id, out var switched), broken is null ? "RUNS" : "BROKEN BEFORE");
                var text = "";
                if (broken is null)
                    try
                    {
                        var other = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(switched));
                        if (directory is not null)
                        {
                            var pair = Path.Combine(directory, $"{written++:D3}");
                            File.WriteAllBytes(pair + "-cpu.lfxp", bytes);
                            File.WriteAllBytes(pair + "-gpu.lfxp", other);
                            File.WriteAllText(pair + ".txt", $"{Path.GetFileNameWithoutExtension(file)}/{card}");
                        }
                    }
                    catch (Exception error) when (error is not OutOfMemoryException) { (verdict, text) = ("REFUSED", $"{error.GetType().Name}: {error.Message}".ReplaceLineEndings(" ")); }
                counts[verdict] = counts.GetValueOrDefault(verdict) + 1;
                Console.WriteLine($"{verdict}\t{name}\t{card}\t{text}");
            }
        }
        Console.WriteLine(string.Join(", ", counts.Select(item => $"{item.Key} {item.Value}")));
    }

    internal static IEnumerable<Guid> Cards(GraphSnapshot graph) => graph.Nodes.SelectMany(node =>
        CpuParticleSchema.IsContainer(node.Kind) ? [node.Id] : node.ChildGraph is { } child ? Cards(child) : []);

    /// <summary>The document with one card switched: its number and nothing else.</summary>
    internal static string Switch(GraphSnapshot graph, Guid id, out GraphSnapshot switched)
    {
        var name = "";
        GraphSnapshot Visit(GraphSnapshot level) => level with
        {
            Nodes = level.Nodes.Select(node =>
            {
                if (node.Id != id) return node.ChildGraph is { } child ? node with { ChildGraph = Visit(child) } : node;
                name = node.Name;
                return node with { Parameters = [.. (node.Parameters ?? []).Where(item => item.Id != RunsOnSetting.ParameterId),
                    new(RunsOnSetting.ParameterId, RunsOnSetting.ParameterType, JsonSerializer.SerializeToElement(RunsOnSetting.Gpu))] };
            }).ToArray()
        };
        switched = Visit(graph);
        return name;
    }
}
