using System.Diagnostics;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Materials;
using LiberaFx.Services.Settings;

namespace LiberaFx.Tests;

// #300 (docs/design/shared-materials.md, sections 4 and 5.0): the project's material parameters (append-only, at most 32,
// 'libera' refused), their storage in the project settings file, the generated shader files and the converter's command.
internal static class MaterialParameterTests
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Material parameters: " + message);
    }

    private static void Refuses(string label, string part, Action action)
    {
        try { action(); }
        catch (InvalidDataException ex)
        {
            Require(ex.Message.Contains(part, StringComparison.Ordinal), $"{label}: the message names '{part}': {ex.Message}");
            return;
        }
        throw new InvalidOperationException("Material parameters: " + label + " must be refused.");
    }

    private static MaterialParameterList Sample() => MaterialParameterList.Append(
        MaterialParameterList.Append(null, "studio", new("Glow", "Edge glow", ["red", "green", "blue", "strength"], [0, 0.25f, 0, 1])), null, new("Heat"));

    public static void Run(string root)
    {
        var list = Sample();
        Require(list.IndexOf("studio.params/Heat") == 1 && MaterialParameterList.Channel(1) == 36 && list.IndexOf("studio.params/heat") == -1,
            "the place in the list is the number");
        Refuses("a duplicate", "twice", () => MaterialParameterList.Append(list, null, new("Glow")));
        Refuses("the owner libera", "libera", () => MaterialParameterList.Append(null, "libera", new("Glow")));
        Refuses("a missing owner", "owner", () => MaterialParameterList.Append(null, null, new("Glow")));
        Refuses("another owner", "stays 'studio'", () => MaterialParameterList.Append(list, "other", new("New")));
        Refuses("a name that is no identifier", "Edge Glow", () => MaterialParameterList.Append(list, null, new("Edge Glow")));
        Refuses("a double underscore", "a__b", () => MaterialParameterList.Append(list, null, new("a__b")));
        Refuses("three defaults", "default", () => MaterialParameterList.Append(list, null, new("New", Default: [1, 2, 3])));
        Refuses("a comment that ends its line", "lane text", () => MaterialParameterList.Append(list, null, new("New", "one\ntwo")));
        var retired = list.Retire("Glow");
        Require(retired.IndexOf("studio.params/Glow") == -1 && retired.IndexOf("studio.params/Heat") == 1, "retiring keeps the other numbers");
        Refuses("a retired name", "twice", () => MaterialParameterList.Append(retired, null, new("Glow")));
        Refuses("a revived entry", "retired", () => MaterialParameterList.RequireAppendOnly(retired, list));
        Refuses("a deleted entry", "never deleted", () => MaterialParameterList.RequireAppendOnly(list, list with { Parameters = [list.Parameters[0]] }));
        Refuses("a moved entry", "stays 'Glow'", () => MaterialParameterList.RequireAppendOnly(list, list with { Parameters = [list.Parameters[1], list.Parameters[0]] }));
        var full = new MaterialParameterList("studio", Enumerable.Range(0, 32).Select(index => new MaterialParameter("P" + index)).ToArray());
        MaterialParameterList.Validate(full);
        Require(MaterialParameterList.Channel(31) + 3 == 159, "32 parameters end at channel 159");
        Refuses("a 33rd parameter", "at most 32", () => MaterialParameterList.Append(full, null, new("P32")));

        Directory.CreateDirectory(root);
        var path = Path.Combine(root, "parameters.lfxsettings");
        ProjectSettingsFile.Save(path, ProjectSettings.Empty with { MaterialParameters = retired });
        var loaded = ProjectSettingsFile.Load(path).MaterialParameters!;
        Require(loaded.Owner == "studio" && loaded.Parameters.Count == 2 && loaded.Parameters[0] is { Retired: true, Meaning: "Edge glow" } glow &&
            glow.Lanes!.SequenceEqual(["red", "green", "blue", "strength"]) && glow.DefaultLane(1) == 0.25f, "the list survives the project settings file");
        File.WriteAllText(path, File.ReadAllText(path).Replace("\"studio\"", "\"libera\""));
        Refuses("a file with the owner libera", path, () => ProjectSettingsFile.Load(path));

        foreach (var (engine, file, vector) in new[] { (MaterialParameterEngine.Unreal, "studio.ush", "float4"),
                     (MaterialParameterEngine.Unity, "studio.hlsl", "float4"), (MaterialParameterEngine.Godot, "studio.gdshaderinc", "vec4") })
        {
            var (name, text) = MaterialParameterFiles.Generate(list, engine).Single();
            Require(name == file && text.Contains("#define LIBERA_CHANNEL_studio_Glow 32\n") && text.Contains("#define LIBERA_CHANNEL_studio_Heat 36\n") &&
                text.Contains($"#define LIBERA_DEFAULT_studio_Glow {vector}(0.0, 0.25, 0.0, 1.0)\n") && text.Contains("// x = red, y = green") && !text.Contains('\r'),
                engine + " file: " + text);
            text = MaterialParameterFiles.Generate(retired, engine).Single().Text;
            Require(!text.Contains("LIBERA_CHANNEL_studio_Glow") && text.Contains("LIBERA_CHANNEL_studio_Heat 36\n"), "a retired parameter has no name and frees no channel");
        }
    }

    // The converter's command: exit codes, --verify, unchanged files, nothing else touched. Run in this process, and once more
    // through the published program when LIBERAFX_CONVERTER_EXE names it.
    public static void RunCommand(string root)
    {
        Command(Path.Combine(root, "command"), arguments => (ParametersCommand.Run(arguments[1..]), ""));
        if (Environment.GetEnvironmentVariable("LIBERAFX_CONVERTER_EXE") is not { Length: > 0 } converter) return;
        Command(Path.Combine(root, "program"), arguments =>
        {
            var start = new ProcessStartInfo(converter) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
            foreach (var argument in arguments) start.ArgumentList.Add(argument);
            using var process = Process.Start(start)!;
            var error = process.StandardError.ReadToEndAsync();
            _ = process.StandardOutput.ReadToEnd();
            process.WaitForExit();
            return (process.ExitCode, error.Result);
        });
    }

    private static void Command(string root, Func<string[], (int Code, string Error)> run)
    {
        Directory.CreateDirectory(root);
        var settings = Path.Combine(root, "project.lfxsettings");
        var output = Path.Combine(root, "out");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { MaterialParameters = Sample() });
        string[] Arguments(string plugin, params string[] more) => ["parameters", "--project", settings, "--plugin", plugin, "--outdir", output, .. more];
        void Exits(int code, string label, params string[] arguments)
        {
            var (actual, error) = run(arguments);
            Require(actual == code, $"{label}: exit code {actual}, expected {code}. {error}");
        }

        Exits(1, "--verify without files", Arguments("unity", "--verify"));
        Require(!Directory.Exists(output), "--verify writes nothing");
        Exits(0, "write", Arguments("unity"));
        var file = Path.Combine(output, "studio.hlsl");
        Require(File.ReadAllText(file) == MaterialParameterFiles.Generate(Sample(), MaterialParameterEngine.Unity).Single().Text, "the command and the editor write the same bytes");
        Exits(0, "--verify of current files", Arguments("unity", "--verify"));
        var old = new DateTime(2020, 1, 1, 0, 0, 0, DateTimeKind.Utc);
        File.SetLastWriteTimeUtc(file, old);
        var other = Path.Combine(output, "mine.hlsl");
        File.WriteAllText(other, "mine");
        Exits(0, "nothing to do", Arguments("unity"));
        Require(File.GetLastWriteTimeUtc(file) == old, "an unchanged file is not written again");
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty with { MaterialParameters = MaterialParameterList.Append(Sample(), null, new("Wind")) });
        Exits(1, "--verify after an append", Arguments("unity", "--verify"));
        Require(File.GetLastWriteTimeUtc(file) == old, "--verify leaves a stale file");
        Exits(0, "write after an append", Arguments("unity"));
        Require(File.ReadAllText(file).Contains("LIBERA_CHANNEL_studio_Wind 40"), "the new parameter is in the file");
        File.WriteAllText(file, "// a file of the project");
        Exits(1, "a file this command did not write", Arguments("unity"));
        Require(File.ReadAllText(file) == "// a file of the project" && File.ReadAllText(other) == "mine" &&
            Directory.GetFiles(output).Length == 2, "other files stay as they are");
        Exits(2, "an unknown plugin", Arguments("other"));
        Exits(2, "a missing option", "parameters", "--project", settings, "--plugin", "unity");
        Exits(2, "an option without its value", "parameters", "--project", settings, "--outdir", "--plugin", "unity");
        Exits(1, "a missing settings file", "parameters", "--project", settings + ".none", "--plugin", "unity", "--outdir", output);
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty);
        Exits(0, "a project without parameters", Arguments("godot", "--verify"));
    }
}
