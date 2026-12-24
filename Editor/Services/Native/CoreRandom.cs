using System.Runtime.InteropServices;

namespace LiberaFx.Services.Native;

/// <summary>#395: the one random rule of LIBERA FX (docs/design/shared-random.md) for the tools of the editor. Core computes it.</summary>
public static class CoreRandom
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate uint WordFunction(uint seed, uint sampleIndex, uint stream);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate double UnitFunction(uint seed, uint sampleIndex, uint stream);

    private static readonly Lazy<WordFunction> CoreWord = new(() => CoreLibrary.Function<WordFunction>("libera_random_word"));
    private static readonly Lazy<UnitFunction> CoreUnit = new(() => CoreLibrary.Function<UnitFunction>("libera_random_unit"));

    /// <summary>32 random bits.</summary>
    public static uint Word(uint seed, uint sampleIndex, uint stream = 0) => CoreWord.Value(seed, sampleIndex, stream);

    /// <summary>A number from 0 up to, but not including, 1.</summary>
    public static double Unit(uint seed, uint sampleIndex, uint stream = 0) => CoreUnit.Value(seed, sampleIndex, stream);
}
