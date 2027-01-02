using System.Collections.Concurrent;
using System.Runtime.InteropServices;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Native;

/// <summary>
/// #291: the native Core (liberafx_native) for the values C# does not compute itself. The editor and the command-line
/// converter both ship the library beside the program and load it here, so both convert to the same bits
/// (LIBERAFX_PREVIEW_NATIVE_LIBRARY names another copy; a source checkout finds Core/build-native).
/// </summary>
public static class CoreLibrary
{
    /// <summary>A LiberaRenderParticle, in doubles. The editor's own graphs read none of it, so a row of zeros is enough; --csharp-declarations holds the number against Core.</summary>
    public const int RenderParticleDoubles = 24;
    private static readonly object Gate = new();
    private static readonly ConcurrentDictionary<string, Delegate> Functions = new();
    private static IntPtr _library;

    /// <summary>A Core function by its exported name, as the delegate type T.</summary>
    public static T Function<T>(string name) where T : Delegate =>
        (T)Functions.GetOrAdd(name, export => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(Handle(), export)));

    private static IntPtr Handle()
    {
        lock (Gate)
        {
            if (_library != IntPtr.Zero) return _library;
            if (!PreviewNativeLibrary.TryResolveLibraryPath(out var path, out _))
                throw new InvalidOperationException("LIBERA FX cannot find its native Core (liberafx_native), which ships beside " +
                    "the editor and the converter. Reinstall LIBERA FX, or set LIBERAFX_PREVIEW_NATIVE_LIBRARY to the library's absolute path.");
            return _library = NativeLibrary.Load(path!);
        }
    }
}
