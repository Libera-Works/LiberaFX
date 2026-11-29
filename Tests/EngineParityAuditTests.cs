using System.Runtime.InteropServices;
using LibraGpu.Core;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Sprite;
using UnityAtlas = LiberaFx.Unity.ParticleAtlas;

internal static class EngineParityAuditTests
{
    [StructLayout(LayoutKind.Sequential)]
    private struct NativeAtlasFrame
    {
        public uint index;
        public float u, v, uvWidth, uvHeight;
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SampleSpriteAtlasDelegate(double frame, uint columns, uint rows, out NativeAtlasFrame atlas);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run()
    {
        VerifyGpuAbiContract();
        VerifyAtlasParity();
        VerifySpriteAnimationBoundary();
        VerifyFluid2DContract();
        Console.WriteLine("Engine parity audit checks (C-03, C-07..C-11) passed.");
    }

    private static void VerifyGpuAbiContract()
    {
        var program = GpuSamples.CreateEmitter();
        var compiled = GpuCompiler.Compile(program);
        var meta = compiled.GetExportMetadata(ShaderFormat.UnityCompute);
        Require(compiled.ParticleStride == 80, "GPU particle stride must match LbGpuParticleLayout::kGpuParticleStrideBytes (80).");
        Require(compiled.UniformBufferBytes == 48, "GPU uniform buffer must match LbGpuParticleLayout::kGpuUniformBufferBytes (48).");
        Require(meta.Uniforms.Count == 10, "GPU uniform ABI must contain all 10 base uniforms.");
        string[] expectedNames = ["capacity", "count", "spawnStart", "spawnCount", "deltaTime", "time", "emitterSeed", "frameIndex", "emitterPosition", "padding"];
        int[] expectedOffsets = [0, 4, 8, 12, 16, 20, 24, 28, 32, 44];
        for (var i = 0; i < expectedNames.Length; i++)
        {
            Require(meta.Uniforms[i].Name == expectedNames[i] && meta.Uniforms[i].ByteOffset == expectedOffsets[i],
                $"GPU uniform ABI mismatch at index {i}: {meta.Uniforms[i].Name}@{meta.Uniforms[i].ByteOffset}.");
        }
        Require(meta.Kernels.All(k => k.ThreadsX == 64), "GPU kernel ThreadsX must match kGpuKernelThreadsX (64).");
    }

    private static void VerifyAtlasParity()
    {
        var nativePath = PreviewNativeLibrary.ResolveLibraryPath();
        var lib = NativeLibrary.Load(nativePath);
        try
        {
            var sampleAtlas = Marshal.GetDelegateForFunctionPointer<SampleSpriteAtlasDelegate>(
                NativeLibrary.GetExport(lib, "libra_sample_sprite_atlas"));

            // Invalid settings (matching LbParticleAtlas.h::ParticleAtlas::valid())
            Require(!new UnityAtlas { enabled = true, columns = 0, rows = 1, fps = 10 }.IsValid, "Zero columns must be invalid.");
            Require(!new UnityAtlas { enabled = true, columns = 65, rows = 1, fps = 10 }.IsValid, "Columns > 64 must be invalid.");
            Require(!new UnityAtlas { enabled = true, columns = 16, rows = 17, fps = 10 }.IsValid, "Total cells > 256 must be invalid.");
            Require(!new UnityAtlas { enabled = true, columns = 2, rows = 2, startFrame = 4, fps = 10 }.IsValid, "startFrame >= total must be invalid.");

            // FPS = 0 holds startFrame
            var fpsZero = new UnityAtlas { enabled = true, columns = 2, rows = 2, startFrame = 2, fps = 0 };
            var f0 = fpsZero.Frame(5.0, 1.0);
            Require(f0 == 2, "FPS=0 must hold startFrame.");
            Require(sampleAtlas(f0, 2, 2, out var nat0) == 0 && nat0.index == 2,
                "C# and C++ atlas index must match at FPS=0.");

            // Non-loop clamps to last frame
            var nonLoop = new UnityAtlas { enabled = true, columns = 2, rows = 2, fps = 10, loop = false };
            var fEnd = nonLoop.Frame(10.0, 1.0);
            Require(fEnd == 3, "Non-loop must clamp to last frame.");
            Require(sampleAtlas(fEnd, 2, 2, out var natEnd) == 0 && natEnd.index == 3,
                "C# and C++ atlas index must match at final non-loop frame.");

            // OverLife with life <= 0 clamps to startFrame
            var overLife = new UnityAtlas { enabled = true, columns = 2, rows = 2, startFrame = 1, overLife = true, loop = false };
            Require(overLife.Frame(0.5, 0.0) == 1, "OverLife with life <= 0 must clamp to startFrame.");

            // Negative / non-finite age clamps to startFrame / 0
            Require(nonLoop.Frame(-2.0, 1.0) == 0 && nonLoop.Frame(double.NaN, 1.0) == 0,
                "Negative/NaN age must clamp cleanly.");
        }
        finally
        {
            NativeLibrary.Free(lib);
        }
    }

    private static void VerifySpriteAnimationBoundary()
    {
        var rejectedEmpty = false;
        try { ParticleSpriteAnimation.Compile(new SpriteAnimationData { TextureWidth = 64, TextureHeight = 64 }, null); }
        catch (InvalidDataException) { rejectedEmpty = true; }
        Require(rejectedEmpty, "Sprite sequence without frames must be rejected.");
    }

    private static void VerifyFluid2DContract()
    {
        var defaults = new Fluid2DSettings();
        Fluid2DCompiler.Validate(defaults);
        var zeroWidth = defaults with { Width = 0 };
        var rejected = false;
        try { Fluid2DCompiler.Validate(zeroWidth); }
        catch (ArgumentException) { rejected = true; }
        Require(rejected, "Zero-width Fluid2DSettings must be rejected.");
    }
}
