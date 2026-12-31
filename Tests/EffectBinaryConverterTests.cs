using System.Diagnostics;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Converter.Cpu;

// The converter program writes what the editor exports (#97): one package per target engine, <name>.<engine>.lfxp.
internal static class EffectBinaryConverterTests
{
    public static void Run()
    {
        var executable = TestEnvironment.ConverterExecutable();
        var directory = Path.Combine(Path.GetTempPath(), "liberafx-effect-binary-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(directory);
        try
        {
            var inputDirectory = Path.Combine(directory, "input");
            Directory.CreateDirectory(inputDirectory);
            var input = Path.Combine(inputDirectory, "effect.lfxproj");
            var output = Path.Combine(directory, "effect.lfxp");
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.CreateNode(GraphNodeKind.Float);
            using (var stream = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
                File.WriteAllBytes(input, stream.ToArray());
            }
            var source = File.ReadAllBytes(input);
            Invoke(executable, ["convert", input, output], expectedSuccess: true);
            var effect = EnginePackageExport.Compile(workspace.CreateSnapshot(), "effect");
            Require(effect.Select(item => item.FileName).SequenceEqual(["effect.unreal.lfxp", "effect.unity.lfxp", "effect.godot.lfxp"]),
                "A project without chosen target engines exports for every engine.");
            RequireExport(directory, effect, "Editor and converter exports differ for the same graph.");
            Require(!File.Exists(output) && Directory.GetFiles(directory, "*.lfxp").Length == effect.Count,
                "The converter writes one package per target engine and nothing under the bare name.");
            foreach (var item in effect)
            {
                var package = SpawnableGroupPackageBinary.Deserialize(File.ReadAllBytes(Path.Combine(directory, item.FileName)));
                Require(package.Templates.Count == 0 && package.TargetEngine == item.Engine.Id,
                    "Simple converter output was not an effect package for its engine.");
            }
            var batchDirectory = Path.Combine(directory, "batch");
            Invoke(executable, ["batch", inputDirectory, batchDirectory], expectedSuccess: true);
            RequireExport(batchDirectory, effect, "Batch conversion used a different binary format.");
            var unsupportedOutput = Path.Combine(directory, "effect.bin");
            Invoke(executable, ["convert", input, unsupportedOutput], expectedSuccess: false);
            Require(!File.Exists(unsupportedOutput), "Converter still writes an unsupported output format.");
            Invoke(executable, ["convert", input, output], expectedSuccess: false);
            RequireExport(directory, effect, "Rejected export damaged an existing binary.");
            Require(source.SequenceEqual(File.ReadAllBytes(input)), "Converter modified its source project.");
            var particle = new GraphWorkspaceViewModel(new UndoRedoManager());
            var spawnable = particle.CreateNode(GraphNodeKind.SpawnableGroup);
            Require(particle.EnterGraph(spawnable), "Cannot enter converter Spawnable fixture.");
            GpuParticleEditorService.Create(particle);
            particle.NavigateToGraph(0);
            var gpuInput = Path.Combine(inputDirectory, "gpu-spawnable.lfxproj");
            using (var stream = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(stream, particle).GetAwaiter().GetResult();
                File.WriteAllBytes(gpuInput, stream.ToArray());
            }
            var gpuOutput = Path.Combine(directory, "gpu-spawnable.lfxp");
            Invoke(executable, ["convert", gpuInput, gpuOutput], expectedSuccess: true);
            RequireExport(directory, EnginePackageExport.Compile(SampleRegeneration.Today(particle.CreateSnapshot()), "gpu-spawnable"),
                "Nested GPU/Spawnable conversion must match the editor's executable package.");
            // A project for one engine still names the engine, and gets no other package.
            var godotOnly = workspace.CreateSnapshot() with { TargetEngines = ["Godot"] };
            var single = new GraphWorkspaceViewModel(new UndoRedoManager());
            single.InitializeFromSnapshot(godotOnly);
            var singleInput = Path.Combine(directory, "single.lfxproj");
            using (var stream = new MemoryStream())
            {
                new ProjectFileService().SaveAsync(stream, single).GetAwaiter().GetResult();
                File.WriteAllBytes(singleInput, stream.ToArray());
            }
            Invoke(executable, ["convert", singleInput, Path.Combine(directory, "single.lfxp")], expectedSuccess: true);
            Require(Directory.GetFiles(directory, "single*.lfxp").Select(Path.GetFileName).SequenceEqual(["single.godot.lfxp"]),
                "A project for one engine exports that engine's package only.");
            var list = Path.Combine(directory, "effects.txt");
            File.WriteAllText(list, "# Relative input paths and renamed nested outputs\n\ninput/effect.lfxproj\n" +
                "input/gpu-spawnable.lfxproj\tparticles/nested.lfxp\n");
            var listed = Path.Combine(directory, "listed");
            Invoke(executable, ["batch", "--list", list, listed], expectedSuccess: true);
            const string listMessage = "List conversion must preserve both simple and nested GPU effect packages.";
            RequireExport(listed, effect, listMessage);
            RequireExport(Path.Combine(listed, "particles"), EnginePackageExport.Compile(SampleRegeneration.Today(particle.CreateSnapshot()), "nested"), listMessage);
            File.WriteAllText(list, "input/effect.lfxproj\t../escaped.lfxp\n");
            Invoke(executable, ["batch-list", list, listed], expectedSuccess: false);
            Require(Directory.GetFiles(directory, "escaped*").Length == 0, "List conversion must keep outputs inside its output directory.");
            File.WriteAllText(list, "input/effect.lfxproj\tsame.lfxp\ninput/gpu-spawnable.lfxproj\tsame.lfxp\n");
            Invoke(executable, ["batch-list", list, listed], expectedSuccess: false);
            Require(Directory.GetFiles(listed, "same*").Length == 0, "Duplicate list outputs must be rejected before any conversion.");
            Batches(executable, directory, input, effect);
            LinkedGroups(executable, directory);
        }
        finally
        {
            Directory.Delete(directory, recursive: true);
        }
    }

    // #74: one broken project of a folder does not stop the others, and the exit status still tells of it.
    private static void Batches(string executable, string directory, string project, IReadOnlyList<EnginePackageExport.EnginePackage> effect)
    {
        var source = Path.Combine(directory, "folder");
        var output = Path.Combine(directory, "folder-output");
        var below = Path.Combine(source, "below", "deeper");
        Directory.CreateDirectory(below);
        File.Copy(project, Path.Combine(source, "effect.lfxproj"));
        File.Copy(project, Path.Combine(below, "effect.lfxproj"));
        File.WriteAllText(Path.Combine(source, "kept.v1.lfxproj~"), "the original of a converted project is no project (#564)");
        Invoke(executable, ["batch", source, output], expectedSuccess: true);
        RequireExport(output, effect, "A folder converts its own projects.");
        // #564: these projects are in today's form, so there is nothing to upgrade.
        var report = Path.Combine(directory, "upgrade.json");
        Invoke(executable, ["upgrade", source, "--check", "--report", report], expectedSuccess: true);
        using (var upgraded = System.Text.Json.JsonDocument.Parse(File.ReadAllText(report)))
            Require(upgraded.RootElement.GetProperty("files").EnumerateArray().Select(file => file.GetProperty("State").GetString()).ToArray() is ["Current", "Current"], "upgrade --check does not name the two projects.");
        Invoke(executable, ["upgrade", Path.Combine(directory, "nowhere")], expectedSuccess: false);
        Invoke(executable, ["upgrade", source, "--unknown"], expectedSuccess: false);
        RequireExport(Path.Combine(output, "below", "deeper"), effect, "A folder converts the projects of the folders below it, into the same folders.");

        var written = Directory.GetFiles(output, "*.lfxp", SearchOption.AllDirectories);
        foreach (var file in written) File.WriteAllText(file, "old");
        Invoke(executable, ["batch", source, output], expectedSuccess: false);
        Require(written.All(file => File.ReadAllText(file) == "old"), "Without --force no file that exists is replaced.");
        // "a" comes first, so what follows it shows that the batch went on.
        var whole = File.ReadAllBytes(project);
        File.WriteAllBytes(Path.Combine(source, "a-half.lfxproj"), whole[..(whole.Length / 2)]);
        File.WriteAllText(Path.Combine(source, "a-text.lfxproj"), "not a project");
        Invoke(executable, ["batch", source, output, "--force"], expectedSuccess: false);
        RequireExport(output, effect, "A broken project must not stop the ones after it.");
        RequireExport(Path.Combine(output, "below", "deeper"), effect, "--force replaces what is there.");
        Require(Directory.GetFiles(output, "*", SearchOption.AllDirectories).Length == written.Length, "A broken project leaves no file, not even a part of one.");
        Invoke(executable, ["batch", Path.Combine(directory, "nowhere"), output], expectedSuccess: false);
        Invoke(executable, ["batch", source, output, "--unknown"], expectedSuccess: false);
    }

    // A linked group is never quietly converted from the old copy in the project.
    private static void LinkedGroups(string executable, string directory)
    {
        var folder = Path.Combine(directory, "groups");
        var library = new GroupAssetLibrary(folder);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var group = workspace.CreateNode(GraphNodeKind.SpawnableGroup);
        Require(workspace.EnterGraph(group), "Cannot enter the linked group.");
        GpuParticleEditorService.Create(workspace);
        workspace.NavigateToGraph(0);
        var saved = workspace.CreateSnapshot();
        var child = saved.Nodes.Single().ChildGraph!;
        var asset = library.Create("Linked", child);
        var linked = saved with { Nodes = [saved.Nodes.Single() with { GroupAsset = new(asset.Id, asset.Revision, false) }] };
        library.Save(asset.Id, asset.Revision, "Emptied", new GraphSnapshot([], []));
        var project = new GraphWorkspaceViewModel(new UndoRedoManager());
        project.InitializeFromSnapshot(linked);
        var input = Path.Combine(directory, "linked.lfxproj");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, project).GetAwaiter().GetResult();
            File.WriteAllBytes(input, stream.ToArray());
        }
        IReadOnlyList<EnginePackageExport.EnginePackage> Expected(GroupCompilationResolver resolver) =>
            EnginePackageExport.Compile(resolver.Resolve(SampleRegeneration.Today(project.CreateSnapshot()), input), "linked");
        var latest = Expected(new([library]));
        var frozen = Expected(new([], useEmbedded: true));
        Require(!latest[0].Bytes.SequenceEqual(frozen[0].Bytes), "The two versions of the group make different packages.");
        string Output(string name) => Path.Combine(directory, name, "linked.lfxp");
        Invoke(executable, ["convert", input, Output("no-library")], expectedSuccess: false);
        Require(!Directory.Exists(Path.Combine(directory, "no-library")) || Directory.GetFiles(Path.Combine(directory, "no-library")).Length == 0,
            "A missing group library writes nothing.");
        Invoke(executable, ["convert", input, Output("latest"), "--groups", folder], expectedSuccess: true);
        RequireExport(Path.Combine(directory, "latest"), latest, "--groups takes the version of the library.");
        Invoke(executable, ["convert", input, Output("frozen"), "--embedded-groups"], expectedSuccess: true);
        RequireExport(Path.Combine(directory, "frozen"), frozen, "--embedded-groups takes the copy in the project.");
    }

    private static void RequireExport(string directory, IReadOnlyList<EnginePackageExport.EnginePackage> expected, string message)
    {
        foreach (var item in expected)
        {
            var file = Path.Combine(directory, item.FileName);
            Require(File.Exists(file) && item.Bytes.SequenceEqual(File.ReadAllBytes(file)), $"{message} ({item.FileName})");
        }
    }

    private static void Invoke(string executable, string[] arguments, bool expectedSuccess)
    {
        var start = new ProcessStartInfo(executable) { UseShellExecute = false, CreateNoWindow = true };
        foreach (var argument in arguments)
        {
            start.ArgumentList.Add(argument);
        }
        using var process = Process.Start(start) ?? throw new InvalidOperationException("Could not start converter.");
        if (!process.WaitForExit(30000))
        {
            process.Kill(entireProcessTree: true);
            throw new InvalidOperationException("Converter timed out.");
        }
        Require((process.ExitCode == 0) == expectedSuccess, "Unexpected converter exit status.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
        {
            throw new InvalidOperationException(message);
        }
    }
}
