using System.Runtime.InteropServices;

namespace LiberaFx.Services.Native;

/// <summary>#398: Core does not load a package that the converter made. The editor shows it in its language.</summary>
public sealed class PackageRefusedException(string effect, string engine, bool unsupported) : InvalidOperationException(
    $"'{effect}' was not exported for {engine}: the runtime cannot load the package. " + (unsupported
        ? "It has a version or a part that the runtime does not know." : "Its contents are not valid.") +
    " This is a fault in LIBERA FX, not in the effect. Please report it with the project file.")
{
    public string Effect => effect;
    public string Engine => engine;
    public bool Unsupported => unsupported;
}

/// <summary>
/// #398: an exported package is loaded once in the native Core, as a game loads it. A package that Core refuses is a fault of
/// the converter, and the export says so with the effect's name instead of leaving it to the game, where the effect is
/// silent. Only for real exports: a preview loads its package in Core anyway. What depends on the game is no fault here:
/// its own C++ nodes, its libraries, its memory limits.
/// </summary>
public static class PackageLoadCheck
{
    // LiberaResult (Core/include/liberafx/Base.h).
    private const int Ok = 0, InvalidBinary = 2, UnsupportedBinary = 3;

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Create(byte[] bytes, ulong count, uint active, ulong memory, uint events, uint instructions, out ulong host);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int Release(ulong host);

    /// <summary>For tests: answers in place of Core.</summary>
    internal static Func<byte[], int>? Loader { get; set; }

    private static int _missing;
    private static string? _note;

    /// <summary>What to tell the user when packages could not be checked: once a run, then null.</summary>
    public static string? TakeNote() => Interlocked.Exchange(ref _note, null);

    /// <summary>Throws when Core refuses the package. A machine without the native library exports unchecked.</summary>
    public static void Require(byte[] package, string effect, string engine)
    {
        if (Refusal(package) is { } result)
            throw new PackageRefusedException(effect, engine, result == UnsupportedBinary);
    }

    /// <summary>The result with which Core refuses the package, or null.</summary>
    internal static int? Refusal(byte[] package) => Load(package) is (InvalidBinary or UnsupportedBinary) and var result ? result : null;

    /// <summary>What Core answers when it makes a host of the package; null without the library.</summary>
    internal static int? Load(byte[] package) => Loader is { } loader ? loader(package) : WithHost(package, _ => { });

    /// <summary>Makes a host of the package, gives it to use, and ends it. Without a host use is not called.</summary>
    internal static int? WithHost(byte[] package, Action<ulong> use)
    {
        Create create;
        Release release;
        try
        {
            create = CoreLibrary.Function<Create>("libera_spawnable_host_create");
            release = CoreLibrary.Function<Release>("libera_spawnable_host_release");
        }
        catch (Exception exception) when (exception is InvalidOperationException or DllNotFoundException or BadImageFormatException or EntryPointNotFoundException)
        {
            if (Interlocked.Exchange(ref _missing, 1) == 0)
                _note = "The exported packages are not checked: the native LIBERA FX library for this computer was not found.";
            return null;
        }
        var result = create(package, (ulong)package.Length, 0, 0, 128, 10000, out var host); // 0: the default limits
        if (result != Ok) return result;
        try { use(host); }
        finally { release(host); }
        return result;
    }
}
