using System.Runtime.InteropServices;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Procedural;

/// <summary>
/// A compiled pixel program (<see cref="ProceduralPixelProgram.Encode(LiberaFx.Models.Graph.GraphNodeSnapshot)"/>) in the portable
/// runtime's own evaluator, the reference of what the engines draw. Values are linear and not cut. Several threads may sample.
/// </summary>
internal sealed class ProceduralPixelEvaluator : IDisposable
{
    private const int ProgramBytes = 48;
    public const int ParticleValues = 24;

    private readonly nint _library, _program, _particle;
    private readonly uint _rows;
    private readonly SampleParticleValues _sample;
    private readonly DrawLines _draw;

    public ProceduralPixelEvaluator(byte[] packet, float[] particle)
    {
        var path = PreviewNativeLibrary.ResolveLibraryPath();
        _library = NativeLibrary.Load(path);
        _program = Marshal.AllocHGlobal(packet.Length);
        _particle = Marshal.AllocHGlobal(ParticleValues * sizeof(float));
        try
        {
            Marshal.Copy(packet, 0, _program, packet.Length);
            Marshal.Copy(particle, 0, _particle, ParticleValues);
            // The packet is the program and its rows (LbPixelProgram.h).
            _rows = (uint)(packet.Length - ProgramBytes) / 16;
            var validate = Marshal.GetDelegateForFunctionPointer<Validate>(NativeLibrary.GetExport(_library, "libera_procedural_pixel_validate"));
            _sample = Marshal.GetDelegateForFunctionPointer<SampleParticleValues>(NativeLibrary.GetExport(_library, "libera_procedural_pixel_sample_particle"));
            _draw = Marshal.GetDelegateForFunctionPointer<DrawLines>(NativeLibrary.GetExport(_library, "libera_procedural_pixel_draw_sized_lines"));
            var result = validate(_program, _program + ProgramBytes, _rows, out var usesTime);
            if (result != 0)
                throw new InvalidDataException($"The native preview runtime rejected this pixel program (result {result}). " +
                    $"Rebuild the native runtime and restart the editor if its DLL is older than the editor. Loaded: {path}");
            UsesTime = usesTime != 0;
        }
        catch
        {
            Dispose();
            throw;
        }
    }

    /// <summary>The picture changes with the local time.</summary>
    public bool UsesTime { get; }

    public void Sample(float u, float v, double time, float[] rgba, nint sampler = 0)
    {
        var result = _sample(_program, _program + ProgramBytes, _rows, u, v, time, sampler, 0, _particle, rgba);
        if (result != 0) throw new InvalidDataException("The procedural preview could not evaluate the pixel program (" + result + ").");
    }

    /// <summary>
    /// Lines of a picture of width x height pixels, 4 values a pixel. Core checks the program at each call, and a long table takes
    /// longer to check than a pixel to draw: ask for many lines at once.
    /// </summary>
    public void Draw(int width, int height, int firstLine, int lines, double time, float[] rgba, nint sampler = 0)
    {
        if (rgba.Length < width * lines * 4) throw new ArgumentException("The lines do not fit.", nameof(rgba));
        var result = _draw(_program, _program + ProgramBytes, _rows, time, (uint)width, (uint)height, (uint)firstLine, (uint)lines, sampler, 0, _particle, rgba);
        if (result != 0) throw new InvalidDataException("The procedural preview could not evaluate the pixel program (" + result + ").");
    }

    public void Dispose()
    {
        Marshal.FreeHGlobal(_particle);
        Marshal.FreeHGlobal(_program);
        NativeLibrary.Free(_library);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SampleParticleValues(nint program, nint rows, uint count, float u, float v, double time,
        nint sampler, nint context, nint particle, [Out] float[] rgba);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int DrawLines(nint program, nint rows, uint count, double time, uint width, uint height, uint firstLine, uint lineCount,
        nint sampler, nint context, nint particle, [Out] float[] rgba);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    internal delegate int SampleTexture(nint context, uint slot, float u, float v, nint rgbaPtr);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Validate(nint program, nint rows, uint count, out uint usesTime);
}
