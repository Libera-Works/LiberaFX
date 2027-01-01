using System.Reflection;
using System.Runtime.Loader;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LiberaFx.Shaders;

/// <summary>
/// Backends known to a host. Built-in backends are registered by the host;
/// external ones are loaded from plugin folders that carry
/// liberafx-shader-backend.json ({ "assembly": "...dll", "type": "Full.TypeName" }).
/// </summary>
public sealed class ShaderBackendRegistry
{
    public const string PluginManifest = "liberafx-shader-backend.json";
    private readonly List<IShaderBackend> _backends = [];

    public ShaderBackendRegistry(IEnumerable<IShaderBackend> builtIn)
    {
        foreach (var backend in builtIn) Add(backend);
    }

    public IReadOnlyList<IShaderBackend> Backends => _backends;

    public IShaderBackend Get(string id) => _backends.SingleOrDefault(item => item.Id == id)
        ?? throw new InvalidDataException($"No shader backend '{id}'. Known: {string.Join(", ", _backends.Select(item => item.Id))}.");

    public void Add(IShaderBackend backend)
    {
        if (backend.ApiVersion != ShaderSdk.ApiVersion)
            throw new InvalidDataException($"Shader backend '{backend.Id}' targets SDK API {backend.ApiVersion}; this host provides {ShaderSdk.ApiVersion}.");
        if (_backends.Any(item => item.Id == backend.Id)) throw new InvalidDataException($"Shader backend '{backend.Id}' is registered twice.");
        _backends.Add(backend);
    }

    /// <summary>Loads every external backend below a folder (one plugin per subfolder).</summary>
    public IReadOnlyList<string> LoadPlugins(string folder)
    {
        var loaded = new List<string>();
        if (!Directory.Exists(folder)) return loaded;
        foreach (var manifestPath in Directory.EnumerateFiles(folder, PluginManifest, SearchOption.AllDirectories).Order(StringComparer.Ordinal))
        {
            using var manifest = JsonDocument.Parse(File.ReadAllText(manifestPath));
            var directory = Path.GetDirectoryName(manifestPath)!;
            var assemblyPath = Path.GetFullPath(Path.Combine(directory, manifest.RootElement.GetProperty("assembly").GetString()!));
            if (!assemblyPath.StartsWith(Path.GetFullPath(directory) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)) // not a neighbour whose name begins with it
                throw new InvalidDataException($"{manifestPath}: the assembly must be inside the plugin folder.");
            var context = new PluginContext(assemblyPath);
            var assembly = context.LoadFromAssemblyPath(assemblyPath);
            var type = assembly.GetType(manifest.RootElement.GetProperty("type").GetString()!, throwOnError: true)!;
            if (!type.IsPublic || type.IsAbstract || !typeof(IShaderBackend).IsAssignableFrom(type) || type.GetConstructor(Type.EmptyTypes) is null)
                throw new InvalidDataException($"{manifestPath}: the type must be a public IShaderBackend with a parameterless constructor.");
            var backend = (IShaderBackend)Activator.CreateInstance(type)!;
            Add(backend);
            loaded.Add(backend.Id);
        }
        return loaded;
    }

    // Shares the SDK contract assembly with the host so IShaderBackend is one type.
    private sealed class PluginContext(string path) : AssemblyLoadContext(isCollectible: false)
    {
        private readonly AssemblyDependencyResolver _resolver = new(path);
        protected override Assembly? Load(AssemblyName name)
        {
            if (name.Name == typeof(IShaderBackend).Assembly.GetName().Name) return null;
            return _resolver.ResolveAssemblyToPath(name) is { } resolved ? LoadFromAssemblyPath(resolved) : null;
        }
    }
}

public sealed record GeneratedShader(IShaderBackend Backend, ShaderModule Module, string Profile, ShaderOutput Output)
{
    public string FullPath(string repositoryRoot) => FullPath(repositoryRoot, Output.Path);
    public string FullPath(string repositoryRoot, string outputPath) => Path.GetFullPath(Path.Combine(repositoryRoot, Backend.PluginRoot, outputPath));

    /// <summary>Every generated file of this output: the main file, then its sources.</summary>
    public IEnumerable<(string Path, string Content)> Files =>
        Output.Sources.Select(item => (item.Path, item.Content)).Prepend((Output.Path, Output.Content));
}

/// <summary>Generates every module for every backend that has an output for it.</summary>
public static class ShaderGenerator
{
    public static IReadOnlyList<GeneratedShader> Generate(IEnumerable<ShaderModule> modules, ShaderBackendRegistry registry,
        ShaderEmitContext? context = null)
    {
        context ??= ShaderEmitContext.Current;
        var result = new List<GeneratedShader>();
        foreach (var module in modules)
            foreach (var (profileName, profile) in module.Profiles.OrderBy(item => item.Key, StringComparer.Ordinal))
                foreach (var backend in registry.Backends)
                    if (profile.Outputs.ContainsKey(backend.Id))
                    {
                        if (!backend.Profiles.Contains(profileName))
                            throw new InvalidDataException($"Shader backend '{backend.Id}' cannot emit profile '{profileName}' of '{module.Id}'.");
                        var output = backend.Emit(module, profileName, context);
                        result.Add(new(backend, module, profileName, output with
                        {
                            Content = output.Content.Replace("\r\n", "\n"),
                            Sources = [.. output.Sources.Select(item => item with { Content = item.Content.Replace("\r\n", "\n") })]
                        }));
                    }
        return result;
    }

    /// <summary>SHA-256 of a generated text with LF line ends, in lower-case hex digits.</summary>
    public static string TextHash(string text) => Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(text.Replace("\r\n", "\n"))));

    /// <summary>One manifest per backend (keyed by its repository-relative path): what was generated and how engines bind it.</summary>
    public static IReadOnlyDictionary<string, string> Manifests(IReadOnlyList<GeneratedShader> shaders, ShaderEmitContext? context = null)
    {
        context ??= ShaderEmitContext.Current;
        return shaders.GroupBy(item => item.Backend).ToDictionary(group => Path.Combine(group.Key.PluginRoot, group.Key.ManifestPath), group => JsonSerializer.Serialize(new
        {
            schemaVersion = 1,
            sdkVersion = context.SdkVersion,
            shaderAbi = context.ShaderAbi,
            backend = group.Key.Id,
            shaders = group.Select(item => new
            {
                module = item.Module.Id,
                moduleVersion = item.Module.Version,
                profile = item.Profile,
                path = item.Output.Path.Replace('\\', '/'),
                textHash = item.Module.Fingerprint ? TextHash(item.Output.Content) : null,
                // Only outputs with sources list them (Godot), so the other manifests stay as they were.
                sources = item.Output.Sources.Count == 0 ? null : item.Output.Sources.Select(source => source.Path.Replace('\\', '/')),
                bindings = item.Output.Bindings.Select(binding => new { name = binding.Name, engineName = binding.EngineName, slot = binding.Slot })
            })
        }, new JsonSerializerOptions
        {
            WriteIndented = true,
            DefaultIgnoreCondition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull
        }).Replace("\r\n", "\n") + "\n");
    }

    /// <summary>Writes (or, with verify, compares) every output and manifest. Returns stale paths.</summary>
    public static IReadOnlyList<string> Write(string repositoryRoot, IReadOnlyList<GeneratedShader> shaders, bool verify)
    {
        var files = shaders.SelectMany(item => item.Files.Select(file => (Path: item.FullPath(repositoryRoot, file.Path), file.Content)))
            .Concat(Manifests(shaders).Select(item => (Path: Path.GetFullPath(Path.Combine(repositoryRoot, item.Key)), Content: item.Value)))
            .Concat(shaders.Where(item => item.Module.Fingerprint && item.Backend.FingerprintPath(item.Output) is not null)
                .Select(item => (Path: item.FullPath(repositoryRoot, item.Backend.FingerprintPath(item.Output)!), Content: TextHash(item.Output.Content))))
            .ToArray();
        var duplicate = files.GroupBy(file => file.Path, StringComparer.OrdinalIgnoreCase).FirstOrDefault(group => group.Count() > 1);
        if (duplicate is not null) throw new InvalidDataException($"Two shaders write {duplicate.Key}.");
        var stale = new List<string>();
        foreach (var (path, content) in files)
        {
            var current = File.Exists(path) ? File.ReadAllText(path).Replace("\r\n", "\n") : null;
            if (current == content) continue;
            stale.Add(path);
            if (verify) continue;
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content, new System.Text.UTF8Encoding(false));
        }
        return stale;
    }
}
