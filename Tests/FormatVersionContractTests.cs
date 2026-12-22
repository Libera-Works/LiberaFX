using System.Reflection;
using System.Text.Json;
using System.Text.RegularExpressions;
using LiberaFx.Models;
using LiberaFx.Converter.Gpu;


// #117 §3: the format versions in the editor (Editor/Models/FormatVersions.cs), the GPU core mirrors, the C++ runtime
// (LbFormatVersions.h), SDK/compatibility.json and the stored projects and group assets all agree; before RC every one
// is 1 (docs/design/format-versions.md).
internal static class FormatVersionContractTests
{
    public static void Run()
    {
        // The repository: LIBERAFX_DATA_ROOT when it is one (suites often point it at an isolated folder), else the
        // working directory or the test output, or one of their parents.
        static string? Repository(string? start)
        {
            for (var directory = string.IsNullOrEmpty(start) ? null : new DirectoryInfo(start); directory is not null; directory = directory.Parent)
                if (File.Exists(Path.Combine(directory.FullName, "SDK", "compatibility.json"))) return directory.FullName;
            return null;
        }
        var root = Repository(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")) ?? Repository(Environment.CurrentDirectory) ??
            Repository(AppContext.BaseDirectory) ?? throw new InvalidOperationException("Run from the repository or set LIBERAFX_DATA_ROOT to it.");
        var csharp = typeof(FormatVersions).GetFields(BindingFlags.Public | BindingFlags.Static)
            .ToDictionary(field => field.Name, field => Convert.ToInt64(field.GetValue(null)), StringComparer.Ordinal);
        Require(csharp.Count >= 14 && csharp.Values.All(value => value == 1), $"Every editor format is version 1 before RC: {Describe(csharp)}.");

        var header = File.ReadAllText(Path.Combine(root, "Core", "include", "liberafx", "engine", "Package", "LbFormatVersions.h"));
        var native = Regex.Matches(header, @"inline\s+constexpr\s+std::uint\d+_t\s+(\w+)\s*=\s*(\d+)\s*;")
            .ToDictionary(match => match.Groups[1].Value, match => long.Parse(match.Groups[2].Value), StringComparer.Ordinal);
        Require(native.Count >= 9, $"LbFormatVersions.h declares the runtime formats: {Describe(native)}.");
        foreach (var (name, value) in native)
        {
            // C++ header constants carry the kLb prefix (kLbSpawnablePackage mirrors FormatVersions.SpawnablePackage).
            Require(name.StartsWith("kLb", StringComparison.Ordinal), $"The runtime's {name} carries the kLb prefix.");
            var mirror = name[3..];
            Require(csharp.TryGetValue(mirror, out var expected) && expected == value,
                $"The runtime's {name} = {value} matches FormatVersions.{mirror} ({(csharp.TryGetValue(mirror, out var found) ? found : "missing")}).");
        }
        Require(GpuExportMetadata.CurrentVersion == FormatVersions.GpuMetadata && CompiledRegisterKernel.PacketVersion == FormatVersions.GpuPacket,
            "The GPU core mirrors the GPU metadata and packet versions.");

        using var compatibility = JsonDocument.Parse(File.ReadAllText(Path.Combine(root, "SDK", "compatibility.json")));
        var sdk = compatibility.RootElement;
        Require(sdk.GetProperty("bytecodeVersion").GetInt64() == FormatVersions.VfxProgram &&
            sdk.GetProperty("spawnablePackageVersion").GetInt64() == FormatVersions.SpawnablePackage &&
            sdk.GetProperty("gpuExecutablePayloadVersion").GetInt64() == FormatVersions.GpuExecutablePayload,
            "SDK/compatibility.json names the same bytecode, package and GPU payload versions as the code.");

        var stale = new List<string>();
        foreach (var path in Directory.EnumerateFiles(Path.Combine(root, "Editor", "Assets"), "*.*", SearchOption.AllDirectories)
                     .Where(path => path.EndsWith(".lfxproj", StringComparison.OrdinalIgnoreCase) || path.EndsWith(".lfxgroup", StringComparison.OrdinalIgnoreCase)))
        {
            using var document = JsonDocument.Parse(File.ReadAllText(path));
            var expected = path.EndsWith(".lfxproj", StringComparison.OrdinalIgnoreCase) ? FormatVersions.Project : FormatVersions.GroupAsset;
            if (!document.RootElement.TryGetProperty("FormatVersion", out var version) || version.GetInt64() != expected)
                stale.Add(Path.GetRelativePath(root, path));
        }
        Require(stale.Count == 0, $"Every stored project and group asset is at the current format: {string.Join(", ", stale)}.");
        Console.WriteLine("Format version contract: editor, GPU core, runtime, compatibility.json and stored assets agree.");
    }

    private static string Describe(IReadOnlyDictionary<string, long> values) => string.Join(", ", values.Select(pair => $"{pair.Key}={pair.Value}"));
    private static void Require(bool valid, string message) { if (!valid) throw new InvalidOperationException(message); }
}
