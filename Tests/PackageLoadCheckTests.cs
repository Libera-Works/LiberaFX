using System.Buffers.Binary;
using System.Diagnostics;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Native;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #398: an export loads its packages once in Core. A refused one is an error with the effect's name; what only the game can
// provide (its C++ nodes: CustomNodeCompilationTests) is none; without the native library the export goes on and says so once.
internal static class PackageLoadCheckTests
{
    public static void Run()
    {
        var graph = LiberaFx.Tests.MeshSurfaceFixture.Create() with { TargetEngines = ["Godot"] };
        var bytes = EnginePackageExport.Compile(graph, "Surface").Single().Bytes;
        Require(PackageLoadCheck.Load(bytes) == 0, "Core loads an exported package.");
        var broken = bytes[..(bytes.Length / 2)];
        Require(PackageLoadCheck.Refusal(broken) is 2, "Core refuses half a package.");
        var version = bytes.ToArray();
        BinaryPrimitives.WriteUInt16LittleEndian(version.AsSpan(4), 999);
        Require(PackageLoadCheck.Refusal(version) is 2 or 3, "Core refuses a package of another version.");
        try { PackageLoadCheck.Require(broken, "Surface", "Godot"); }
        catch (PackageRefusedException exception) when (exception.Message.Contains("'Surface'", StringComparison.Ordinal) && exception.Message.Contains("Godot", StringComparison.Ordinal))
        {
            Require(PackageLoadCheck.TakeNote() is null, "With the library there is nothing to note.");
            WithoutLibrary();
            Console.WriteLine("Package load check: a refused package names its effect and engine, and a computer without the native library still exports.");
            return;
        }
        throw new InvalidOperationException("A refused package must stop the export with the effect's name.");
    }

    // Two effects converted where the library is missing: both are written, one note. (An effect with a shape or a point set
    // needs Core to be converted at all, #291.)
    private static void WithoutLibrary()
    {
        var folder = Path.Combine(Path.GetTempPath(), "liberafx-load-check-" + Guid.NewGuid().ToString("N"));
        var input = Path.Combine(folder, "input");
        Directory.CreateDirectory(input);
        try
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.CreateNode(GraphNodeKind.Float);
            using var project = new MemoryStream();
            new ProjectFileService().SaveAsync(project, workspace).GetAwaiter().GetResult();
            foreach (var name in new[] { "A", "B" }) File.WriteAllBytes(Path.Combine(input, name + ".lfxproj"), project.ToArray());
            var start = new ProcessStartInfo(TestEnvironment.ConverterExecutable()) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true };
            foreach (var argument in new[] { "batch", input, Path.Combine(folder, "output") }) start.ArgumentList.Add(argument);
            start.Environment["LIBERAFX_PREVIEW_NATIVE_LIBRARY"] = Path.Combine(folder, "missing.dll");
            using var process = Process.Start(start)!;
            var errors = process.StandardError.ReadToEnd();
            process.WaitForExit();
            Require(process.ExitCode == 0 && Directory.GetFiles(Path.Combine(folder, "output"), "*.lfxp").Length == 6, "Both effects are written for three engines: " + errors);
            Require(errors.Split("are not checked").Length == 2, "One note says that nothing was checked: " + errors);
        }
        finally { Directory.Delete(folder, recursive: true); }
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
