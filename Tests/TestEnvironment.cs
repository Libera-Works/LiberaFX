using LiberaFx.Services.Preview;

// #305: what a suite needs from its environment. A check never returns success because a variable or file is missing:
// it throws here, or, when the machine itself lacks something (a platform, an installed tool), it logs a LIBERA-SKIP line,
// which run-dotnet-suites.py counts and names in its summary (the same line as the engine tests, Tools/liberatools/test_skips.py).
internal static class TestEnvironment
{
    // LIBERAFX_NATIVE_TEST_LIBRARY, else the library the editor itself would load (the build puts it beside the tests).
    public static string NativeLibrary() =>
        Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath();

    public static string ConverterExecutable()
    {
        var path = Environment.GetEnvironmentVariable("LIBERAFX_CONVERTER_EXE");
        return !string.IsNullOrEmpty(path) && Path.IsPathFullyQualified(path) && File.Exists(path) ? path
            : throw new InvalidOperationException("Set LIBERAFX_CONVERTER_EXE to a LiberaFxConverter built from this checkout " +
                $"(absolute path; now '{path}'). run-dotnet-suites.py builds one for the suites that need it.");
    }

    public static void Skip(string condition, string reason) => Console.WriteLine($"LIBERA-SKIP {{{condition}}} {reason}");
}
