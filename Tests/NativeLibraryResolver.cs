using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;

// Engine runtime files linked into these tests (Contracts\*) import "liberafx_native" by name; resolve it to the
// library the test run names (LIBERAFX_NATIVE_TEST_LIBRARY, else LIBERAFX_PREVIEW_NATIVE_LIBRARY).
internal static class NativeLibraryResolver
{
    [ModuleInitializer]
    internal static void Register() =>
        NativeLibrary.SetDllImportResolver(typeof(NativeLibraryResolver).Assembly, Resolve);

    private static IntPtr Resolve(string name, Assembly assembly, DllImportSearchPath? path)
    {
        if (name != "liberafx_native") return IntPtr.Zero;
        foreach (var variable in new[] { "LIBERAFX_NATIVE_TEST_LIBRARY", "LIBERAFX_PREVIEW_NATIVE_LIBRARY" })
            if (Environment.GetEnvironmentVariable(variable) is { Length: > 0 } file && NativeLibrary.TryLoad(file, out var handle))
                return handle;
        return IntPtr.Zero;
    }
}
