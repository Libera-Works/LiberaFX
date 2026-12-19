using LiberaFx.Models.Graph;
using LiberaFx.Services.Materials;
using LiberaFx.Services.Settings;

/// <summary>
/// "parameters" (#300, docs/design/shared-materials.md, section 5.0): writes the shader files of a project's material
/// parameters for one engine plugin. Exit codes: 0 written or up to date, 1 stale (--verify) or failed, 2 wrong arguments.
/// </summary>
internal static class ParametersCommand
{
    public static int Run(IReadOnlyList<string> args)
    {
        try { return Write(args); }
        catch (Exception exception) when (exception is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
        {
            Console.Error.WriteLine(exception.Message);
            return 1;
        }
    }

    private static int Write(IReadOnlyList<string> args)
    {
        string? project = null, plugin = null, directory = null;
        bool verify = false, own = false;
        for (var index = 0; index < args.Count; index++)
        {
            var value = index + 1 < args.Count && !args[index + 1].StartsWith("--", StringComparison.Ordinal) ? args[index + 1] : null;
            switch (args[index])
            {
                case "--verify": verify = true; break;
                case "--libera": own = true; break; // LIBERA FX's own list: the files the plugins ship
                case "--project" when value is not null && project is null: project = Path.GetFullPath(value); index++; break;
                case "--plugin" when value is not null && plugin is null: plugin = value; index++; break;
                case "--outdir" when value is not null && directory is null: directory = Path.GetFullPath(value); index++; break;
                default: return Wrong($"Unknown, repeated or incomplete option '{args[index]}'.");
            }
        }
        if ((project is null) != own || plugin is null || directory is null) return Wrong("--project (or --libera), --plugin and --outdir are required.");
        MaterialParameterEngine engine;
        switch (plugin)
        {
            case "unreal": engine = MaterialParameterEngine.Unreal; break;
            case "unity": engine = MaterialParameterEngine.Unity; break;
            case "godot": engine = MaterialParameterEngine.Godot; break;
            default: return Wrong($"Unknown plugin '{plugin}': use unreal, unity or godot.");
        }
        // A missing file would read as empty settings; here it is a wrong path.
        if (!own && !File.Exists(project)) throw new FileNotFoundException($"The project settings file {project} does not exist.");
        var list = own ? LiberaMaterialParameters.List : ProjectSettingsFile.Load(project!).EffectiveMaterialParameters;
        if (list.Parameters.Count == 0)
        {
            Console.WriteLine($"{project} has no material parameters; nothing to write.");
            return 0;
        }
        var changed = MaterialParameterFiles.Write(list, engine, directory, verify);
        foreach (var path in changed) Console.WriteLine($"{(verify ? "stale" : "wrote")}: {path}");
        Console.WriteLine($"{list.Parameters.Count} material parameter(s) of '{list.Owner}' for {plugin}: {(changed.Count == 0 ? "up to date" : $"{changed.Count} file(s) {(verify ? "stale" : "written")}")}.");
        if (!verify || changed.Count == 0) return 0;
        Console.Error.WriteLine("The material parameter files are out of date. Run the same command without --verify.");
        return 1;
    }

    private static int Wrong(string message)
    {
        Console.Error.WriteLine(message);
        Console.Error.WriteLine("Usage: LiberaFxConverter parameters --project <project.lfxsettings> --plugin unreal|unity|godot --outdir <directory> [--verify]");
        return 2;
    }
}
