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

    private static MaterialParameterList Sample() => new MaterialParameterList("studio", [])
        .Append(new("Glow", "Edge glow", ["red", "green", "blue", "strength"], [0, 0.25f, 0, 1])).Append(new("Heat"));

    public static void Run(string root)
    {
        var list = Sample();
        Require(list.IndexOf("studio.params/Heat") == 1 && MaterialParameterList.Channel(1) == 36 && list.IndexOf("studio.params/heat") == -1,
            "the place in the list is the number");
        Refuses("a duplicate", "twice", () => list.Append(new("Glow")));
        Refuses("the owner libera", "libera", () => ProjectOwner.Validate("libera"));
        foreach (var bad in new[] { "", "Studio", "my.studio", "a__b", "1a", new string('a', 65) }) Refuses("the owner " + bad, "owner", () => ProjectOwner.Validate(bad));
        Refuses("parameters without an owner", "owner", () => new MaterialParameterList("", []).Append(new("Glow")));
        Refuses("another owner while it is used", "stays 'studio'", () => ProjectOwner.RequireUnchanged("studio", "other", ["studio.params/Glow"]));
        ProjectOwner.RequireUnchanged("studio", "other", []);
        Refuses("a name that is no identifier", "Edge Glow", () => list.Append(new("Edge Glow")));
        Refuses("a double underscore", "a__b", () => list.Append(new("a__b")));
        Refuses("three defaults", "default", () => list.Append(new("New", Default: [1, 2, 3])));
        Refuses("a comment that ends its line", "lane text", () => list.Append(new("New", "one\ntwo")));
        var retired = list.Retire("Glow");
        Require(retired.IndexOf("studio.params/Glow") == -1 && retired.IndexOf("studio.params/Heat") == 1, "retiring keeps the other numbers");
        Refuses("a retired name", "twice", () => retired.Append(new("Glow")));
        Refuses("a revived entry", "retired", () => MaterialParameterList.RequireAppendOnly(retired, list));
        Refuses("a deleted entry", "never deleted", () => MaterialParameterList.RequireAppendOnly(list, list with { Parameters = [list.Parameters[0]] }));
        Refuses("a moved entry", "stays 'Glow'", () => MaterialParameterList.RequireAppendOnly(list, list with { Parameters = [list.Parameters[1], list.Parameters[0]] }));
        var full = new MaterialParameterList("studio", Enumerable.Range(0, 32).Select(index => new MaterialParameter("P" + index)).ToArray());
        MaterialParameterList.Validate(full);
        Require(MaterialParameterList.Channel(31) + 3 == 159, "32 parameters end at channel 159");
        Refuses("a 33rd parameter", "at most 32", () => full.Append(new("P32")));

        Directory.CreateDirectory(root);
        var path = Path.Combine(root, "parameters.lfxsettings");
        ProjectSettingsFile.Save(path, Settings(retired));
        var loaded = ProjectSettingsFile.Load(path).EffectiveMaterialParameters;
        Require(loaded.Owner == "studio" && loaded.Parameters.Count == 2 && loaded.Parameters[0] is { Retired: true, Meaning: "Edge glow" } glow &&
            glow.Lanes!.SequenceEqual(["red", "green", "blue", "strength"]) && glow.DefaultLane(1) == 0.25f, "the list survives the project settings file");
        File.WriteAllText(path, File.ReadAllText(path).Replace("\"studio\"", "\"libera\""));
        Refuses("a file with the owner libera", path, () => ProjectSettingsFile.Load(path));
        ProjectSettingsFile.Save(path, ProjectSettings.Empty with { Owner = "studio" });
        Require(ProjectSettingsFile.Load(path) is { Owner: "studio", OwnerUsers.Count: 0 }, "an owner without parameters is kept");
        Refuses("saving parameters without an owner", "owner", () => ProjectSettingsFile.Save(path, ProjectSettings.Empty with { MaterialParameters = list.Parameters }));
        Service(Path.Combine(root, "owner"));

        foreach (var (engine, file, vector) in new[] { (MaterialParameterEngine.Unreal, "studio.ush", "float4"),
                     (MaterialParameterEngine.Unity, "studio.hlsl", "float4"), (MaterialParameterEngine.Godot, "studio.gdshaderinc", "vec4") })
        {
            var (name, text) = MaterialParameterFiles.Generate(list, engine)[0];
            Require(name == file && text.Contains("#define LIBERA_CHANNEL_studio_Glow 32\n") && text.Contains("#define LIBERA_CHANNEL_studio_Heat 36\n") &&
                text.Contains($"#define LIBERA_DEFAULT_studio_Glow {vector}(0.0, 0.25, 0.0, 1.0)\n") && text.Contains("// x = red, y = green") && !text.Contains('\r'),
                engine + " file: " + text);
            text = MaterialParameterFiles.Generate(retired, engine)[0].Text;
            Require(!text.Contains("LIBERA_CHANNEL_studio_Glow") && text.Contains("LIBERA_CHANNEL_studio_Heat 36\n"), "a retired parameter has no name and frees no channel");
        }
    }

    private static ProjectSettings Settings(MaterialParameterList list) =>
        ProjectSettings.Empty with { Owner = list.Owner, MaterialParameters = list.Parameters };

    // Every save goes through one check: the owner changes until something uses it, then it stays.
    private static void Service(string root)
    {
        Directory.CreateDirectory(root);
        var service = new TeamProfilesService(Path.Combine(root, "profiles.json"));
        var id = service.Active.Id;
        Require(service.SaveOwner(id, "first") && service.SaveOwner(id, "studio"), "an unused owner may change: " + service.Status);
        Require(!service.SaveOwner(id, "libera") && service.Active.Settings.Owner == "studio", "'libera' is refused");
        Require(service.SaveMaterialParameters(id, Sample()) && service.Active.Settings.OwnerUsers.Contains("studio.params/Glow"), "save: " + service.Status);
        Require(!service.SaveOwner(id, "other") && service.Status.Contains("studio.params/Glow", StringComparison.Ordinal), "a used owner stays: " + service.Status);
        Require(!service.SaveMaterialParameters(id, Sample() with { Owner = "other" }), "parameters cannot bring another owner");
        Require(!service.SaveMaterialParameters(id, Sample() with { Parameters = [Sample().Parameters[0]] }), "a parameter is not deleted");
        Require(service.Active.Settings is { Owner: "studio", MaterialParameters.Count: 2 }, "a refused save changes nothing");
    }

    // The converter's command: exit codes, --verify, unchanged files, nothing else touched. Run in this process, and once more
    // through the converter program itself.
    public static void RunCommand(string root)
    {
        Command(Path.Combine(root, "command"), arguments => (ParametersCommand.Run(arguments[1..]), ""));
        var converter = TestEnvironment.ConverterExecutable();
        PixelProgramCompilerTests.ToldByTheConverter(Path.Combine(root, "heavy"));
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
        ProjectSettingsFile.Save(settings, Settings(Sample()));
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
        Require(File.ReadAllText(file) == MaterialParameterFiles.Generate(Sample(), MaterialParameterEngine.Unity)[0].Text, "the command and the editor write the same bytes");
        Exits(0, "--verify of current files", Arguments("unity", "--verify"));
        var written = File.ReadAllText(file);
        File.WriteAllText(file, written.Replace("\n", "\r\n", StringComparison.Ordinal));
        Exits(0, "--verify of a checkout with other line ends", Arguments("unity", "--verify"));
        File.WriteAllText(file, written);
        var old = new DateTime(2020, 1, 1, 0, 0, 0, DateTimeKind.Utc);
        File.SetLastWriteTimeUtc(file, old);
        var other = Path.Combine(output, "mine.hlsl");
        File.WriteAllText(other, "mine");
        Exits(0, "nothing to do", Arguments("unity"));
        Require(File.GetLastWriteTimeUtc(file) == old, "an unchanged file is not written again");
        ProjectSettingsFile.Save(settings, Settings(Sample().Append(new("Wind"))));
        Exits(1, "--verify after an append", Arguments("unity", "--verify"));
        Require(File.GetLastWriteTimeUtc(file) == old, "--verify leaves a stale file");
        Exits(0, "write after an append", Arguments("unity"));
        Require(File.ReadAllText(file).Contains("LIBERA_CHANNEL_studio_Wind 40"), "the new parameter is in the file");
        File.WriteAllText(file, "// a file of the project");
        Exits(1, "a file this command did not write", Arguments("unity"));
        Require(File.ReadAllText(file) == "// a file of the project" && File.ReadAllText(other) == "mine" &&
            Directory.GetFiles(output).Length == 1 + MaterialParameterFiles.Generate(Sample(), MaterialParameterEngine.Unity).Count, "other files stay as they are");
        Exits(2, "an unknown plugin", Arguments("other"));
        Exits(2, "a missing option", "parameters", "--project", settings, "--plugin", "unity");
        Exits(2, "an option without its value", "parameters", "--project", settings, "--outdir", "--plugin", "unity");
        Exits(1, "a missing settings file", "parameters", "--project", settings + ".none", "--plugin", "unity", "--outdir", output);
        ProjectSettingsFile.Save(settings, ProjectSettings.Empty);
        Exits(0, "a project without parameters", Arguments("godot", "--verify"));
    }
}
