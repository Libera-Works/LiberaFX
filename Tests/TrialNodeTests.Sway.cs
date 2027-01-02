using System.Diagnostics;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

/// <summary>2: a move with a memory of the birth and a random phase, in the folder of a user's pack (Tests/Fixtures/TrialPack). Nothing else of the project says that the node is there.</summary>
internal static partial class TrialNodeTests
{
    private const string Sway = "studio.nodes.trial.Sway";

    /// <summary>Runs <paramref name="act"/> in a project that has the pack, with its node folder and its settings file.</summary>
    private static void WithPack(Action<string, string> act)
    {
        var root = Directory.CreateTempSubdirectory("liberafx-trial-").FullName;
        try
        {
            var (source, nodes, settings) = (Path.Combine(Fixtures, "TrialPack"), Path.Combine(root, "nodes"), Path.Combine(root, "project.lfxsettings"));
            foreach (var file in Directory.EnumerateFiles(source, "*", SearchOption.AllDirectories))
            {
                var copy = Path.Combine(nodes, "trial", Path.GetRelativePath(source, file));
                Directory.CreateDirectory(Path.GetDirectoryName(copy)!);
                File.Copy(file, copy);
            }
            ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { Owner = "studio" });
            act(nodes, settings);
        }
        finally
        {
            ProjectNodePacks.Use([], null);
            Directory.Delete(root, recursive: true);
        }
    }

    private static void EachGraphOfSway(Action<string, GraphSnapshot> look) => WithPack((nodes, _) =>
    {
        ProjectNodePacks.Use([nodes], "studio");
        Require(PackNodes.Load([], out var problems).Count == 1 && problems.Count == 0, "The pack: " + string.Join("\n", problems));
        foreach (var place in NodeContentTests.Places.Where(place => place.Graph.EndsWith("/update", StringComparison.Ordinal)))
            look($"Sway in {place}", NodeContentTests.Host(place, [$"final = {Sway}(speed: NUMBER)"]));
    });

    private static void SwayInAPack(IntPtr library) => WithPack((nodes, settings) =>
    {
        // As the editor has it.
        var profiles = new TeamProfilesService(Path.Combine(Path.GetDirectoryName(nodes)!, "profiles.json"));
        Require(profiles.Save(profiles.Active.Id, "Trial", "", nodes) && profiles.SetProjectSettingsFile(profiles.Active.Id, settings), profiles.Status);
        using var catalog = new NodeDefinitionCatalog(profiles);
        Right(catalog.AvailableDefinitions.SingleOrDefault(item => item.QualifiedName == Sway) ?? throw new InvalidOperationException("The editor does not offer Sway. " + catalog.Warnings));

        // Without a width it is the place of the birth, which Position itself forgets.
        var home = Play(library, Particle([$"final = {Sway}(width: (0, 0, 0))"]));
        Require(home.All(steps => steps.All(at => at == steps[0])) && home.Select(steps => steps[0]).Distinct().Count() == home.Count, "Sway without a width is the place of the birth, which is another one for each particle.");

        // It sways by its width and no more.
        var moves = Play(library, Particle([$"one = {Sway}(width: (1, 0, 0))", $"rest = {Sway}(width: (0, 0, 0))", "final = one - rest"]));
        Require(moves.All(steps => steps.All(at => Math.Abs(at.X) <= 1.0001 && Near(at.Y, 0) && Near(at.Z, 0))), "Sway leaves its width.");
        // Ten steps are nearly half a radian to each side of a turning point, so more than 0.1. A particle that was seen for two steps there hardly moves.
        var longer = moves.Where(steps => steps.Count >= 10).ToArray();
        Require(longer.Length > 20 && longer.All(steps => steps.Max(at => at.X) - steps.Min(at => at.X) > 0.05), "Sway moves along its width.");

        // Standing still, only the phase is left: another one for each particle and for each card, and the same in every step.
        var phases = Play(library, Particle([$"one = {Sway}(width: (1, 0, 0), speed: 0)", $"two = {Sway}(width: (0, 0, 1), speed: 0)", "final = one - two"]));
        Require(phases.All(steps => steps.All(at => Near(at.X, steps[0].X) && Near(at.Z, steps[0].Z))), "The phase of a particle stays.");
        Require(phases.Select(steps => MathF.Round(steps[0].X, 4)).Distinct().Count() > phases.Count * 3 / 4, "Particles have the same phase.");
        Require(phases.Count(steps => Near(Math.Abs(steps[0].X), Math.Abs(steps[0].Z))) < phases.Count / 4, "Two cards have the same phase.");

        var graph = Particle([$"final = {Sway}(speed: 2)"]);
        SameOnTheGpu(library, "Sway", graph);

        // As the command line has it, in a program of its own.
        var (input, output) = (Directory.CreateDirectory(Path.Combine(Path.GetDirectoryName(nodes)!, "effects")).FullName, Path.Combine(Path.GetDirectoryName(nodes)!, "out"));
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        using (var saved = File.Create(Path.Combine(input, "Sway.lfxproj"))) new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
        using var process = Process.Start(new ProcessStartInfo(TestEnvironment.ConverterExecutable(), ["batch", input, output, "--nodes", nodes, "--project", settings])
            { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true })!;
        var printed = process.StandardOutput.ReadToEndAsync();
        var errors = process.StandardError.ReadToEnd();
        process.WaitForExit();
        Require(process.ExitCode == 0 && Directory.GetFiles(output, "*.lfxp", SearchOption.AllDirectories).Length > 0, $"The command line: {errors}{printed.Result}");
    });
}
