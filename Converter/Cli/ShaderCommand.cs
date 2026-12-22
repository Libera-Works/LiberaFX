using LiberaFx.Shaders;
using LiberaFx.Shaders.Backends;

/// <summary>
/// "shaders": generates every engine's shaders from the portable modules in
/// Core/Shared/Shaders with the built-in backends (plus external backend
/// plugins). --verify only reports stale files (CI).
/// </summary>
internal static class ShaderCommand
{
    public const string ModulesFolder = "Core/Shared/Shaders";

    public static int Run(IReadOnlyList<string> args)
    {
        if (args.Contains("--project")) return ProjectShaderCommand.Run(args);
        var verify = false;
        string? root = null;
        var plugins = new List<string>();
        for (var index = 0; index < args.Count; index++)
        {
            switch (args[index])
            {
                case "--verify": verify = true; break;
                case "--root" when index + 1 < args.Count: root = Path.GetFullPath(args[++index]); break;
                case "--plugins" when index + 1 < args.Count: plugins.Add(Path.GetFullPath(args[++index])); break;
                default: Console.Error.WriteLine($"Unknown shaders option '{args[index]}'."); return 2;
            }
        }
        root ??= FindRepositoryRoot(Environment.CurrentDirectory) ?? throw new DirectoryNotFoundException("Run inside the LiberaFX repository or pass --root.");
        var registry = BuiltInShaderBackends.CreateRegistry();
        foreach (var folder in plugins)
            foreach (var id in registry.LoadPlugins(folder)) Console.WriteLine($"Loaded shader backend {id}.");
        var modules = ShaderModule.LoadAll(Path.Combine(root, ModulesFolder));
        var shaders = ShaderGenerator.Generate(modules, registry);
        var stale = ShaderGenerator.Write(root, shaders, verify);
        foreach (var path in stale)
            Console.WriteLine($"{(verify ? "stale" : "wrote")}: {Path.GetRelativePath(root, path).Replace('\\', '/')}");
        Console.WriteLine($"Libera Shader SDK {ShaderSdk.Version} (ABI {ShaderSdk.ShaderAbi}): {modules.Count} module(s), {shaders.Count} output(s), {stale.Count} {(verify ? "stale" : "updated")}.");
        if (verify && stale.Count != 0)
        {
            Console.Error.WriteLine("Generated shaders are out of date. Run: LiberaFxConverter shaders");
            return 1;
        }
        return 0;
    }

    internal static string? FindRepositoryRoot(string start)
    {
        for (var directory = new DirectoryInfo(start); directory is not null; directory = directory.Parent)
            if (File.Exists(Path.Combine(directory.FullName, "LiberaFx.slnx"))) return directory.FullName;
        return null;
    }
}
