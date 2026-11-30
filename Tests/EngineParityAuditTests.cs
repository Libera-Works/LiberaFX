using System.Runtime.InteropServices;
using LibraGpu.Core;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Sprite;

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
            for (var frame = 0; frame < 4; ++frame)
            {
                Require(sampleAtlas(frame, 2, 2, out var atlas) == 0 && atlas.index == frame &&
                    atlas.u == (frame % 2) * .5f && atlas.v == (frame / 2) * .5f,
                    "Sprite atlas coordinates must agree with Core.");
            }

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
