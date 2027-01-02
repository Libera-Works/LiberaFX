using System.IO.Compression;
using System.Text.Json;

namespace LiberaFx.Services.EnginePlugins;

/// <summary>#365: the files of a plugin that can be installed: a download of a release, or a checkout of the sources.</summary>
public sealed class PluginFiles : IDisposable
{
    public const string Manifest = ".libera-install-manifest.json", VersionFile = "VERSION.json";
    private readonly IDisposable? _source;
    private readonly Dictionary<string, Func<Stream>> _files = new(PluginInstall.Names);
    private Dictionary<string, string>? _hashes;

    private PluginFiles(PluginEngine engine, IDisposable? source = null) => (Engine, _source) = (engine, source);

    public PluginEngine Engine { get; }
    /// <summary>The release; empty for a checkout.</summary>
    public string Version { get; private set; } = "";
    /// <summary>The one version of Unreal that the compiled plugin is for; empty when Unreal compiles it.</summary>
    public string EngineVersion { get; private set; } = "";

    public Stream Open(string file) => _files[file]();

    /// <summary>The SHA-256 of every file, by its path in the folder of the plugin. Takes a second or two for a large plugin.</summary>
    public IReadOnlyDictionary<string, string> Hashes => _hashes ??= _files.ToDictionary(file => file.Key, file => { using var stream = file.Value(); return PluginInstall.Hash(stream); }, PluginInstall.Names);

    /// <summary>A file LiberaFor&lt;engine&gt;-&lt;version&gt;.zip of a release. Only the folder that belongs into the project is used. Closes <paramref name="file"/> at the end.</summary>
    public static PluginFiles FromZip(Stream file, string path, EngineProject project)
    {
        ZipArchive zip;
        try { zip = new(file, ZipArchiveMode.Read); }
        catch (InvalidDataException) { file.Dispose(); throw new PluginProblem("NoPlugin", path, project.Engine); }
        var found = new PluginFiles(project.Engine, zip);
        try
        {
            var start = project.Plugin + "/";
            foreach (var entry in zip.Entries)
            {
                var name = entry.FullName.Replace('\\', '/');
                if (!name.StartsWith(start, StringComparison.Ordinal) || name.EndsWith('/') || name == start + Manifest) continue;
                name = PluginInstall.Checked(name[start.Length..]);
                if (!found._files.TryAdd(name, () => entry.Open())) throw new PluginProblem("NoPlugin", path, project.Engine);
            }
            if (!found._files.ContainsKey(VersionFile)) throw new PluginProblem("NoPlugin", path, project.Engine);
            using var version = JsonDocument.Parse(found.Open(VersionFile));
            string Said(string key) => version.RootElement.TryGetProperty(key, out var value) && value.ValueKind == JsonValueKind.String ? value.GetString()! : "";
            if (Said("engine") != project.Engine.ToString()) throw new PluginProblem("NoPlugin", path, project.Engine);
            (found.Version, found.EngineVersion) = (Said("buildVersion"), Said("unrealEngineVersion"));
            if (found.EngineVersion.Length > 0 && project.EngineVersion.Length > 0 && found.EngineVersion != project.EngineVersion)
                throw new PluginProblem("OtherEngineVersion", found.EngineVersion, project.EngineVersion);
            return found;
        }
        catch (Exception error) when (error is JsonException or InvalidDataException) { found.Dispose(); throw new PluginProblem("NoPlugin", path, project.Engine); }
        catch { found.Dispose(); throw; }
    }

    /// <summary>The folder above <paramref name="program"/> with the sources of LIBERA FX, when the editor was built there.</summary>
    public static string? CheckoutOf(string program)
    {
        for (var folder = new DirectoryInfo(program); folder is not null; folder = folder.Parent)
            if (File.Exists(Path.Combine(folder.FullName, "Plugins/Unreal/LiberaRuntimeForUnreal/LiberaRuntimeForUnreal.uplugin")) && File.Exists(Path.Combine(folder.FullName, ReadyList)))
                return folder.FullName;
        return null;
    }

    private const string ReadyList = "Tools/Packaging/copy-ready.json"; // packaging.py makes the folders of a release from the same list

    private sealed record Ready(string Folder, string[] Items, string[] LeftOut, bool Metas, Dictionary<string, string> Required, Dictionary<string, string> Optional);

    /// <summary>The Unity or Godot plugin of a checkout, with the native libraries that were built there for this computer. Unreal gets a link instead.</summary>
    /// <param name="program">The folder of the editor: its build puts liberafx_native there.</param>
    public static PluginFiles FromCheckout(string checkout, PluginEngine engine, string program)
    {
        var ready = JsonSerializer.Deserialize<Dictionary<string, Ready>>(File.ReadAllText(Path.Combine(checkout, ReadyList)), new JsonSerializerOptions(JsonSerializerDefaults.Web))![engine.ToString()];
        var found = new PluginFiles(engine);
        var source = Path.Combine(checkout, "Plugins", engine.ToString());
        void Add(string name, string file) => found._files[name.Replace('\\', '/')] = () => new FileStream(file, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        foreach (var item in ready.Items)
        {
            var path = Path.Combine(source, item);
            if (!Directory.Exists(path)) { Add(item, path); continue; }
            foreach (var file in Directory.EnumerateFiles(path, "*", SearchOption.AllDirectories))
            {
                var name = Path.GetRelativePath(source, file).Replace('\\', '/');
                // What the builds of the tests leave beside the sources is no part of the plugin.
                if (!ready.LeftOut.Any(left => name.StartsWith(left + "/", StringComparison.Ordinal)) && !name.Split('/').Any(part => part is "bin" or "obj")) Add(name, file);
            }
        }
        Add("LICENSE", Path.Combine(checkout, "LICENSE"));
        var system = OperatingSystem.IsWindows() ? "win-x64/" : OperatingSystem.IsMacOS() ? "osx-arm64/" : "linux-x64/";
        string[] built = [program, .. new[] { "build-native/Release", "build-native", "build-godot/bin/Release", "build-godot/bin" }.Select(folder => Path.Combine(checkout, "Core", folder))];
        foreach (var (library, place) in ready.Required.Concat(ready.Optional))
        {
            var name = Path.GetFileName(library);
            if (name.EndsWith(".gdextension", StringComparison.Ordinal)) { Add(place, Path.Combine(source, name)); continue; }
            if (!library.StartsWith(system, StringComparison.Ordinal)) continue;
            if (built.Select(folder => Path.Combine(folder, name)).FirstOrDefault(File.Exists) is not { } file)
                throw new PluginProblem("BuildFirst", name, engine == PluginEngine.Unity
                    ? "cmake -S Core -B Core/build-native -DLIBERAFX_BUILD_INTEROP=ON\ncmake --build Core/build-native --config Release --target liberafx_native liberafx_live_preview_shared"
                    : "cmake -S Plugins/Godot -B Core/build-godot -DGODOT_CPP_DIR=<godot-cpp 4.8>\ncmake --build Core/build-godot --config Release");
            Add(place, file);
            if (ready.Metas) Add(place + ".meta", Path.Combine(checkout, "Tools/Packaging/Unity", name + ".meta"));
        }
        return found;
    }

    public void Dispose() => _source?.Dispose();
}
