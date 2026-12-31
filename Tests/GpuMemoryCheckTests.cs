using System.Diagnostics;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Resources;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Native;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Tests;

// The graphics memory of a scope at the export (limit effect-gpu-memory): one scope over the limit is an error with name, size and advice,
// one over half of it a warning. Core counts and decides.
internal static class GpuMemoryCheckTests
{
    private const ulong MiB = 1024 * 1024;

    public static void Run()
    {
        var limit = (ulong)GpuScopeMemory.LimitMiB * MiB;
        Require(GpuMemoryCheck.Fits(0, limit) && !GpuMemoryCheck.Fits(0, limit + 1) && GpuMemoryCheck.Fits(limit / 2, limit / 2) && !GpuMemoryCheck.Fits(limit / 2, limit / 2 + 1),
            "Limits.json and Core have one limit.");

        // The effect itself: 32,768 particles with a Trail of 64 points, the largest that one system may have, need less than half of the limit.
        // The particles alone would need a tenth of it. With fluids in the same scope it is more: Core adds up all of them.
        var trail = Scope(Trail(0)).Bytes;
        Require(trail > 150 * MiB && trail < limit / 2 && Compile(Trail(0)).LargeScopes.Count == 0, $"A Trail counts: {trail} bytes.");
        var large = Compile(Trail(1)).LargeScopes.Single();
        Require(large is { Effect: "Big", Group: null } && large.Bytes == trail + 144 * MiB && large.Warning.Contains($"'Big' needs {large.MiB} MiB of the 512 MiB", StringComparison.Ordinal) &&
            large.Warning.Contains("[limit effect-gpu-memory", StringComparison.Ordinal), "A Trail and a fluid: " + large.Warning);
        var refused = Refused(Trail(3));
        Require(refused.Scope is { Effect: "Big", Group: null } && refused.Scope.Bytes > limit && refused.Message.Contains($"'Big' needs {refused.Scope.MiB} MiB", StringComparison.Ordinal) && refused.Message.Contains("Lower the capacity", StringComparison.Ordinal),
            "One scope over the limit is an error with name, size and advice: " + refused.Message);

        // A Spawnable Group, by its name. A fluid of 1024 x 1024 has 144 MiB.
        Require(Compile(Fluids(1)).LargeScopes.Count == 0, "Three instances of 144 MiB fit.");
        var group = Compile(Fluids(2)).LargeScopes.Single();
        Require(group is { Group: "Shot", Bytes: 288 * MiB } && group.Warning.Contains("'Shot'", StringComparison.Ordinal) && group.Warning.Contains("Two instances", StringComparison.Ordinal), group.Warning);
        var tooLarge = Refused(Fluids(4));
        Require(tooLarge.Scope is { Group: "Shot", Bytes: 576 * MiB }, tooLarge.Message);

        // The editor says it in its language, with every number in its place.
        foreach (var text in new[] { MainViewModel.DescribeExportError(refused), MainViewModel.DescribeExportError(tooLarge), MainViewModel.DescribeLargeScope(large), MainViewModel.DescribeLargeScope(group) })
            Require(text.Contains("Big", StringComparison.Ordinal) && text.Contains("512 MiB", StringComparison.Ordinal) && !text.Contains('{') && !text.StartsWith("Messages.", StringComparison.Ordinal), text);
        Require(MainViewModel.DescribeExportError(tooLarge).Contains("Shot", StringComparison.Ordinal) && MainViewModel.DescribeLargeScope(group).Contains("288", StringComparison.Ordinal), "The editor names the group.");
        CommandLine();
        Console.WriteLine($"GPU memory at the export: {large.MiB} MiB warn, {refused.Scope.MiB} MiB are refused; the group's name, the editor's texts and the converter's exit code.");
    }

    private static EnginePackageExport.EnginePackage Compile(GraphSnapshot graph) => EnginePackageExport.Compile(graph with { TargetEngines = ["Godot"] }, "Big").Single();

    private static GpuMemoryException Refused(GraphSnapshot graph)
    {
        try { Compile(graph); }
        catch (GpuMemoryException exception) { return exception; }
        throw new InvalidOperationException("A scope over the limit must stop the export.");
    }

    private static GpuScopeMemory Scope(GraphSnapshot graph)
    {
        var package = EnginePackageExport.BuildFor(graph with { TargetEngines = ["Godot"] }, EngineTargets.Require("Godot"));
        return GpuMemoryCheck.Scopes(SpawnableGroupPackageBinary.Serialize(package), package, "Big").Single();
    }

    private static GraphSnapshot Trail(int fluids)
    {
        var graph = TopologyLayerTests.GpuParticles(Node(TopologyLayer.TrailKind.Value, ("points", 64)), 32_768);
        return RibbonTestGraphs.Direct(fluids == 0 ? graph : graph with { Nodes = [.. graph.Nodes, Container(fluids)] });
    }

    private static GraphNodeSnapshot Container(int fluids) => LocalFieldTestGraphs.Container([.. Enumerable.Range(0, fluids).Select(_ =>
        GpuParticleEditorService.WithState(Node("Fluid2D"), new GpuEditorState { Fluid2D = new LiberaFx.Converter.Gpu.Fluid2DSettings { Width = 1024, Height = 1024, PressureIterations = 1 } }))]);

    private static GraphSnapshot Fluids(int count)
    {
        var shot = Node("SpawnableGroup") with { Name = "Shot", ChildGraph = new GraphSnapshot([Node("LifeTime", ("seconds", 1d)), Container(count)], []) };
        var fire = Node("InputSignal", ("name", "fire"));
        return RibbonTestGraphs.Direct(new GraphSnapshot([fire, shot], [new(fire.Id, shot.Id, "spawn", "then")]) { AutoDestroyWhenIdle = false });
    }

    // The converter: a warning leaves exit code 0 and is printed once for three engines; an error writes nothing.
    private static void CommandLine()
    {
        var folder = Directory.CreateTempSubdirectory("liberafx-gpu-memory-").FullName;
        try
        {
            foreach (var (name, count, exit) in new[] { ("Large", 2, 0), ("TooLarge", 4, 1) })
            {
                var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
                workspace.InitializeFromSnapshot(Fluids(count));
                using var project = new MemoryStream();
                new ProjectFileService().SaveAsync(project, workspace).GetAwaiter().GetResult();
                var input = Directory.CreateDirectory(Path.Combine(folder, name)).FullName;
                File.WriteAllBytes(Path.Combine(input, name + ".lfxproj"), project.ToArray());
                var start = new ProcessStartInfo(TestEnvironment.ConverterExecutable(), ["batch", input, Path.Combine(folder, name + "-out")]) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
                using var process = Process.Start(start)!;
                var printed = process.StandardOutput.ReadToEndAsync();
                var errors = process.StandardError.ReadToEnd();
                process.WaitForExit();
                var written = Directory.Exists(Path.Combine(folder, name + "-out")) ? Directory.GetFiles(Path.Combine(folder, name + "-out"), "*.lfxp").Length : 0;
                Require((process.ExitCode == 0) == (exit == 0) && written == (exit == 0 ? 3 : 0) && errors.Split("'Shot'").Length == 2, $"{name}: exit {process.ExitCode}, {written} packages: {errors}{printed.Result}");
            }
        }
        finally { Directory.Delete(folder, recursive: true); }
    }

    private static GraphNodeSnapshot Node(string kind, params (string Id, object Value)[] values)
    {
        var definition = GraphNodeDefinition.All.Single(item => item.Kind.Value == kind);
        return new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory, Parameters: values.Select(value =>
            new NodeParameterSnapshot(value.Id, definition.Parameters.Single(parameter => parameter.Id == value.Id).Type, JsonSerializer.SerializeToElement(value.Value))).ToArray());
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
