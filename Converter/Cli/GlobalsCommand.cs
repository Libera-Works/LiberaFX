using LiberaFx.Models.Graph;
using LiberaFx.Services.Globals;
using LiberaFx.Services.Settings;

/// <summary>
/// "globals" (#290, docs/design/global-game-io.md, section 5): writes the ids and typed functions of a project's Global Game
/// I/O for the game's code. Exit codes: 0 written or up to date, 1 stale (--verify) or failed, 2 wrong arguments.
/// </summary>
internal static class GlobalsCommand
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
        var verify = false;
        for (var index = 0; index < args.Count; index++)
        {
            var value = index + 1 < args.Count && !args[index + 1].StartsWith("--", StringComparison.Ordinal) ? args[index + 1] : null;
            switch (args[index])
            {
                case "--verify": verify = true; break;
                case "--project" when value is not null && project is null: project = Path.GetFullPath(value); index++; break;
                case "--plugin" when value is not null && plugin is null: plugin = value; index++; break;
                case "--outdir" when value is not null && directory is null: directory = Path.GetFullPath(value); index++; break;
                default: return Wrong($"Unknown, repeated or incomplete option '{args[index]}'.");
            }
        }
        if (project is null || plugin is null || directory is null) return Wrong("--project, --plugin and --outdir are required.");
        if (!GlobalGameIoFiles.Plugins.Contains(plugin)) return Wrong($"Unknown plugin '{plugin}': use {string.Join(", ", GlobalGameIoFiles.Plugins)}.");
        // A missing file would read as empty settings; here it is a wrong path.
        if (!File.Exists(project)) throw new FileNotFoundException($"The project settings file {project} does not exist.");
        var list = GlobalGameIo.RequireIds(ProjectSettingsFile.Load(project).EffectiveGlobalGameIo, project);
        // An empty list still gives its file: one written before must lose the names that are gone.
        var changed = GlobalGameIoFiles.Write(list, plugin, directory, verify);
        foreach (var path in changed) Console.WriteLine($"{(verify ? "stale" : "wrote")}: {path}");
        Console.WriteLine($"{list.Count} global(s) for {plugin}: {(changed.Count == 0 ? "up to date" : $"{changed.Count} file(s) {(verify ? "stale" : "written")}")}.");
        if (!verify || changed.Count == 0) return 0;
        Console.Error.WriteLine("The files of the globals are out of date. Run the same command without --verify.");
        return 1;
    }

    private static int Wrong(string message)
    {
        Console.Error.WriteLine(message);
        Console.Error.WriteLine("Usage: LiberaFxConverter globals --project <project.lfxsettings> --plugin unreal|unity|godot|c --outdir <directory> [--verify]");
        return 2;
    }
}
