using System.Runtime.InteropServices;
using LiberaFx.Converter.Gpu;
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
        var meta = compiled.GetExportMetadata();
        Require(compiled.ParticleStride == GpuParticleLayout.Bytes(compiled.ParticleLayout) && compiled.ParticleStride is 32 or 48 or 64, "A GPU particle has two to four rows of 16 bytes (LbGpuLayout.generated.h).");
        // #225: the header no longer carries the uniform record size (byte 28 is the constant pool's word count).
        Require(compiled.RegisterKernels.All(k => BitConverter.ToUInt32(k.SerializeLittleEndian(), 8) == 32),
            "LGPK packets must declare 32-byte instructions (LbGpuParticleLayout::kLbGpuInstructionBytes).");
        Require(meta.Kernels.All(k => k.ThreadsX == 64), "GPU kernel ThreadsX must match kLbGpuKernelThreadsX (64).");
    }

    private static void VerifyAtlasParity()
    {
        var nativePath = PreviewNativeLibrary.ResolveLibraryPath();
        var lib = NativeLibrary.Load(nativePath);
        try
        {
            var sampleAtlas = Marshal.GetDelegateForFunctionPointer<SampleSpriteAtlasDelegate>(
                NativeLibrary.GetExport(lib, "libera_sample_sprite_atlas"));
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
        rejected = false;
        try { Fluid2DCompiler.Validate(defaults with { ExposureCompensation = 1.01f }); }
        catch (ArgumentException) { rejected = true; }
        Require(rejected, "An exposure compensation above 1 must be rejected.");
        Require(!Fluid2DCompiler.Serialize(defaults).Contains("exposureCompensation", StringComparison.Ordinal) &&
                Fluid2DCompiler.Parse(Fluid2DCompiler.Serialize(defaults with { ExposureCompensation = .75f })).ExposureCompensation == .75f,
            "The exposure compensation round-trips.");
    }
}
