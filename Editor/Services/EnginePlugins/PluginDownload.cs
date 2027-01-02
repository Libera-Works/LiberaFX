using System.Text.Json;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.EnginePlugins;

/// <summary>#365: gets the plugin of a release after the user's click. The editor does not contain the plugins: compiled for two versions of Unreal they are larger than itself.</summary>
public static class PluginDownload
{
    /// <summary>Tests answer the requests here; nothing in the tests reaches the network.</summary>
    internal static Func<HttpMessageHandler> Handler { get; set; } = FileDownload.Network;

    private static string Folder => Path.Combine(AppDataDirectory.Root, "LiberaFx", "engine-plugins");

    /// <summary>The files for <paramref name="project"/> of the release <paramref name="version"/>. The download is deleted when they are closed.</summary>
    public static async Task<PluginFiles> RunAsync(EngineProject project, string version, IProgress<double> progress, CancellationToken cancel)
    {
        var (name, address, size, hash) = await FindAsync(project, version, cancel);
        Directory.CreateDirectory(Folder);
        var file = new FileStream(Path.Combine(Folder, Guid.NewGuid().ToString("N") + ".download"), FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None, 1 << 16, FileOptions.DeleteOnClose);
        try
        {
            await FileDownload.RunAsync(Handler(), new(address), size, file, progress, cancel);
            return await Task.Run(() =>
            {
                file.Position = 0;
                if (file.Length != size || !string.Equals(PluginInstall.Hash(file), hash, StringComparison.OrdinalIgnoreCase)) throw new PluginProblem("WrongDownload", name);
                file.Position = 0;
                return PluginFiles.FromZip(file, name, project);
            }, CancellationToken.None);
        }
        catch { await file.DisposeAsync(); throw; }
    }

    private static async Task<(string Name, string Address, long Size, string Hash)> FindAsync(EngineProject project, string version, CancellationToken cancel)
    {
        const int most = 4 << 20;
        using var answer = new MemoryStream();
        await FileDownload.RunAsync(Handler(), new($"https://api.github.com/repos/Libera-Works/LiberaFX/releases/tags/v{Uri.EscapeDataString(version)}"), most, answer, null, cancel);
        var start = $"LiberaFor{project.Engine}-{version}";
        // Compiled for the project's version of Unreal when the release has it, else the sources, which Unreal compiles.
        string[] wanted = project.Engine == PluginEngine.Unreal && OperatingSystem.IsWindows() && project.EngineVersion.Length > 0
            ? [$"{start}-UE{project.EngineVersion}-win64.zip", start + ".zip"] : [start + ".zip"];
        try
        {
            using var release = JsonDocument.Parse(answer.ToArray());
            var files = release.RootElement.GetProperty("assets").EnumerateArray().ToDictionary(asset => asset.GetProperty("name").GetString()!);
            if (wanted.FirstOrDefault(files.ContainsKey) is not { } name) throw new PluginProblem("NotInRelease", wanted[^1], version);
            var hash = files[name].TryGetProperty("digest", out var digest) ? digest.GetString() : null;
            if (hash?.StartsWith("sha256:", StringComparison.Ordinal) != true) throw new PluginProblem("WrongDownload", name);
            var address = files[name].GetProperty("browser_download_url").GetString()!;
            if (!address.StartsWith("https://github.com/Libera-Works/LiberaFX/", StringComparison.Ordinal)) throw new PluginProblem("WrongDownload", name);
            return (name, address, files[name].GetProperty("size").GetInt64(), hash["sha256:".Length..]);
        }
        catch (Exception error) when (error is JsonException or KeyNotFoundException or InvalidOperationException or ArgumentException) { throw new PluginProblem("NotInRelease", wanted[^1], version); }
    }
}
