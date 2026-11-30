namespace LiberaFx.Services.Preview;

internal static class PreviewNativeLibrary
{
    public static string ResolveLibraryPath(string? explicitPath = null) =>
        TryResolveLibraryPath(out var path, out var error, explicitPath)
            ? path!
            : throw new InvalidDataException(error);

    public static bool TryResolveLibraryPath(out string? libraryPath, out string? errorMessage, string? explicitPath = null)
    {
        var path = explicitPath ?? Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY");
        var fileName = OperatingSystem.IsWindows() ? "liberafx_native.dll"
            : OperatingSystem.IsMacOS() ? "libliberafx_native.dylib" : "libliberafx_native.so";
        if (string.IsNullOrWhiteSpace(path))
        {
            var bundled = Path.Combine(AppContext.BaseDirectory, fileName);
            if (File.Exists(bundled))
            {
                path = bundled;
            }
            else
            {
                for (var dir = new DirectoryInfo(AppContext.BaseDirectory); dir is not null; dir = dir.Parent)
                {
#if DEBUG
                    string[] configs = ["Debug", "Release"];
#else
                    string[] configs = ["Release", "Debug"];
#endif
                    foreach (var config in configs)
                    {
                        var candidate = Path.Combine(dir.FullName, "Runtime", "build-native", config, fileName);
                        if (File.Exists(candidate)) { path = candidate; break; }
                    }
                    if (path is null && !OperatingSystem.IsWindows())
                    {
                        var legacyCandidate = Path.Combine(dir.FullName, "Runtime", "build-native", fileName);
                        if (File.Exists(legacyCandidate)) path = legacyCandidate;
                    }
                    if (path is not null) break;
                }
                path ??= bundled;
            }
        }
        if (!Path.IsPathFullyQualified(path) || !File.Exists(path))
        {
            libraryPath = null;
            errorMessage = $"Native preview requires a built native runtime. Set " +
                $"LIBERAFX_PREVIEW_NATIVE_LIBRARY to an existing absolute {fileName} path, or place it beside the editor; then resync preview.";
            return false;
        }
        libraryPath = path;
        errorMessage = null;
        return true;
    }

}
