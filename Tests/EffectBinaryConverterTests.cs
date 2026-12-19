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
            RequireExport(directory, EnginePackageExport.Compile(particle.CreateSnapshot(), "gpu-spawnable"),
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
            RequireExport(Path.Combine(listed, "particles"), EnginePackageExport.Compile(particle.CreateSnapshot(), "nested"), listMessage);
            File.WriteAllText(list, "input/effect.lfxproj\t../escaped.lfxp\n");
            Invoke(executable, ["batch-list", list, listed], expectedSuccess: false);
            Require(Directory.GetFiles(directory, "escaped*").Length == 0, "List conversion must keep outputs inside its output directory.");
            File.WriteAllText(list, "input/effect.lfxproj\tsame.lfxp\ninput/gpu-spawnable.lfxproj\tsame.lfxp\n");
            Invoke(executable, ["batch-list", list, listed], expectedSuccess: false);
            Require(Directory.GetFiles(listed, "same*").Length == 0, "Duplicate list outputs must be rejected before any conversion.");
        }
        finally
        {
            Directory.Delete(directory, recursive: true);
        }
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
