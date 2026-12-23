using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Procedural;

internal sealed record ProceduralTexturePreviewFrame(int Width, int Height, byte[] Pixels, bool UsesTime)
{
    /// <summary>Not null: the pixels show values around 0 (grey), this far to white and black; the alpha is 0 everywhere.</summary>
    public float? ValueRange { get; init; }
}

internal static class ProceduralTexturePreview
{
    private const int ProgramBytes = 48;

    // Use the portable runtime's pixel evaluator, rather than a second implementation
    // of noise, masks and gradients which could disagree with the exported effect.
    public static ProceduralTexturePreviewFrame Render(GraphNodeSnapshot node, double time,
        CancellationToken cancellation, int size = 128, IReadOnlyList<ProceduralTexturePreviewFrame?>? textures = null, bool asInput = false, bool partial = false)
    {
        // asInput: the pixels are sampled by a material, so they stay colours. partial: the picture of one node (PictureKey).
        if (size is < 16 or > ProceduralPictureFile.MaximumSize || !double.IsFinite(time) || time < 0) throw new ArgumentOutOfRangeException(nameof(size));
        var kind = ProceduralResourceSchema.Name(node.Kind);
        if (kind is not ("ProceduralTexture" or "ProceduralMaterial")) throw new ArgumentException("Select a procedural texture or material.");
        var bytes = Convert.FromBase64String(partial ? PictureKey(node) : Key(node));
        var libraryPath = PreviewNativeLibrary.ResolveLibraryPath();
        var library = NativeLibrary.Load(libraryPath);
        var memory = Marshal.AllocHGlobal(bytes.Length);
        var particle = Marshal.AllocHGlobal(24 * sizeof(float));
        try
        {
            Marshal.Copy(bytes, 0, memory, bytes.Length);
            // An example (Procedural.PictureExample): a white particle, so a material times its colour shows its own colour, at
            // half of a life of one second, so what follows the age is neither at its start nor gone, with the middle seed (0 to 1), so an offset by "seed - 0.5" is none. Its custom values are 0.
            Marshal.Copy([.5f, .5f, 1, .5f, 1, 1, 1, 1, .. new float[16]], 0, particle, 24);
            var validate = Marshal.GetDelegateForFunctionPointer<Validate>(NativeLibrary.GetExport(library, "libera_procedural_pixel_validate"));
            var draw = Marshal.GetDelegateForFunctionPointer<DrawLines>(NativeLibrary.GetExport(library, "libera_procedural_pixel_draw_sized_lines"));
            // The packet is the program and its rows (LbPixelProgram.h).
            var (rows, count) = (memory + ProgramBytes, (uint)(bytes.Length - ProgramBytes) / 16);
            var validation = validate(memory, rows, count, out var usesTime);
            if (validation != 0)
                throw new InvalidDataException($"The native preview runtime rejected this pixel program (result {validation}). " +
                    $"Rebuild the native runtime and restart the editor if its DLL is older than the editor. Loaded: {libraryPath}");
            SampleTexture sampler = (_, slot, u, v, rgbaPtr) =>
            {
                var tex = textures is not null && slot < (uint)textures.Count ? textures[(int)slot] : null;
                float r = 1, g = 1, b = 1, a = 1;
                if (tex is not null && tex.Width > 0 && tex.Height > 0)
                {
                    var fu = u - MathF.Floor(u);
                    var fv = v - MathF.Floor(v);
                    var px = Math.Clamp((int)(fu * tex.Width), 0, tex.Width - 1);
                    var py = Math.Clamp((int)(fv * tex.Height), 0, tex.Height - 1);
                    var idx = (py * tex.Width + px) * 4;
                    a = tex.Pixels[idx + 3] / 255f;
                    var invA = a > 1e-4f ? 1f / a : 0f;
                    b = tex.Pixels[idx] / 255f * invA;
                    g = tex.Pixels[idx + 1] / 255f * invA;
                    r = tex.Pixels[idx + 2] / 255f * invA;
                }
                Marshal.Copy(new[] { r, g, b, a }, 0, rgbaPtr, 4);
                return 0;
            };
            var samplerPtr = Marshal.GetFunctionPointerForDelegate(sampler);
            // Core checks the program at each call, and a long table takes longer to check than a pixel to draw: many lines at once.
            const int band = 16;
            var drawn = new float[size * band * 4];
            var pixels = new byte[size * size * 4];
            var values = new float[size * size * 3];
            var (range, visible) = (0f, false);
            for (var y = 0; y < size; y++)
            {
                if (y % band == 0)
                {
                    cancellation.ThrowIfCancellationRequested();
                    var result = draw(memory, rows, count, time, (uint)size, (uint)y, (uint)Math.Min(band, size - y), samplerPtr, 0, particle, drawn);
                    if (result != 0) throw new InvalidDataException("The procedural preview could not evaluate the pixel program (" + result + ").");
                }
                for (var x = 0; x < size; x++)
                {
                    var rgba = drawn.AsSpan((y % band * size + x) * 4, 4);
                    var offset = (y * size + x) * 4;
                    var alpha = Math.Clamp(rgba[3], 0, 1);
                    rgba[..3].CopyTo(values.AsSpan((y * size + x) * 3));
                    visible |= alpha > 0;
                    for (var c = 0; c < 3; c++) if (float.IsFinite(rgba[c])) range = Math.Max(range, Math.Abs(rgba[c]));
                    // Avalonia consumes premultiplied BGRA pixels.
                    pixels[offset] = Channel(rgba[2] * alpha);
                    pixels[offset + 1] = Channel(rgba[1] * alpha);
                    pixels[offset + 2] = Channel(rgba[0] * alpha);
                    pixels[offset + 3] = Channel(alpha);
                }
            }
            GC.KeepAlive(sampler);
            // With no alpha anywhere a colour picture would be empty although the program writes data (a distortion offset).
            var data = !asInput && !visible && range > 0;
            if (data)
                for (var i = 0; i < size * size; i++)
                {
                    for (var c = 0; c < 3; c++) pixels[i * 4 + 2 - c] = Channel(.5f + .5f * values[i * 3 + c] / range);
                    pixels[i * 4 + 3] = 255;
                }
            return new(size, size, pixels, usesTime != 0) { ValueRange = data ? range : null };
        }
        finally { Marshal.FreeHGlobal(particle); Marshal.FreeHGlobal(memory); NativeLibrary.Free(library); }
    }
    /// <summary>The program a picture is drawn from: two nodes with the same key have the same picture.</summary>
    public static string Key(GraphNodeSnapshot node) => Key(node, Recipe(node), ProceduralResourceSchema.Name(node.Kind)!);
    /// <summary>
    /// The same for the small picture of one node. It runs only here, so it has the registers of a texture: the compiler
    /// need not look for a good order, which it would do for every node after every edit. With a node that only a material
    /// can have (the particle's values, texture slots, depth fade) it stays a material: Core refuses it as a texture.
    /// </summary>
    public static string PictureKey(GraphNodeSnapshot node)
    {
        var recipe = Recipe(node);
        return Key(node, recipe, recipe.Operations.Any(op => ProceduralResourceSchema.IsMaterialOnly(op.Kind)) ? ProceduralResourceSchema.Name(node.Kind)! : "ProceduralTexture");
    }
    private static ProceduralRecipe Recipe(GraphNodeSnapshot node) => ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(node));
    private static string Key(GraphNodeSnapshot node, ProceduralRecipe recipe, string kind) => ProceduralDefinitionWriter.Encode(kind, recipe, node,
        Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));

    /// <summary>
    /// The material's raw RGBA at one UV for one particle colour, through the native reference evaluator (signed
    /// values unclamped: what a Render Texture target stores; post-process.md §1.4).
    /// </summary>
    public static float[] SampleParticle(GraphNodeSnapshot node, float u, float v, float[] particleColor, double time = 0)
    {
        var kind = ProceduralResourceSchema.Name(node.Kind) ?? throw new ArgumentException("Not a procedural producer.");
        var recipe = ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(node));
        var bytes = Convert.FromBase64String(ProceduralDefinitionWriter.Encode(kind, recipe, node,
            Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId)));
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var memory = Marshal.AllocHGlobal(bytes.Length);
        var particle = Marshal.AllocHGlobal(24 * sizeof(float));
        try
        {
            Marshal.Copy(bytes, 0, memory, bytes.Length);
            var values = new float[24];
            Array.Copy(particleColor, 0, values, 4, 4);
            Marshal.Copy(values, 0, particle, values.Length);
            var validate = Marshal.GetDelegateForFunctionPointer<Validate>(NativeLibrary.GetExport(library, "libera_procedural_pixel_validate"));
            var sample = Marshal.GetDelegateForFunctionPointer<SampleParticleValues>(NativeLibrary.GetExport(library, "libera_procedural_pixel_sample_particle"));
            // The packet is the program and its rows (LbPixelProgram.h).
            var (rows, count) = (memory + ProgramBytes, (uint)(bytes.Length - ProgramBytes) / 16);
            var validation = validate(memory, rows, count, out _);
            if (validation != 0) throw new InvalidDataException($"The native runtime rejected this pixel program (result {validation}).");
            var rgba = new float[4];
            var result = sample(memory, rows, count, u, v, time, 0, 0, particle, rgba);
            if (result != 0) throw new InvalidDataException("The native runtime could not evaluate the pixel program (" + result + ").");
            return rgba;
        }
        finally { Marshal.FreeHGlobal(particle); Marshal.FreeHGlobal(memory); NativeLibrary.Free(library); }
    }
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SampleParticleValues(nint program, nint rows, uint count, float u, float v, double time,
        nint sampler, nint context, nint particle, [Out] float[] rgba);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int DrawLines(nint program, nint rows, uint count, double time, uint size, uint firstLine, uint lineCount, nint sampler, nint context, nint particle, [Out] float[] rgba);
    private static byte Channel(float value) => (byte)Math.Clamp((int)MathF.Round(Math.Clamp(value, 0, 1) * 255), 0, 255);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int SampleTexture(nint context, uint slot, float u, float v, nint rgbaPtr);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Validate(nint program, nint rows, uint count, out uint usesTime);
}
