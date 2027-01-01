using System.Runtime.InteropServices;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Procedural;

internal sealed record ProceduralTexturePreviewFrame(int Width, int Height, byte[] Pixels, bool UsesTime)
{
    /// <summary>Not null: the pixels show values around 0 (grey), this far to white and black; the alpha is 0 everywhere.</summary>
    public float? ValueRange { get; init; }
    /// <summary>The same picture as a screen shows its light (<see cref="RgbaColor.ToScreen"/>): <see cref="Pixels"/> are the numbers. Null: the numbers are what is shown.</summary>
    public byte[]? Screen { get; init; }
}

internal static class ProceduralTexturePreview
{
    // Use the portable runtime's pixel evaluator, rather than a second implementation
    // of noise, masks and gradients which could disagree with the exported effect.
    public static ProceduralTexturePreviewFrame Render(GraphNodeSnapshot node, double time,
        CancellationToken cancellation, int size = 128, IReadOnlyList<ProceduralTexturePreviewFrame?>? textures = null, bool asInput = false, bool partial = false)
    {
        // asInput: the frame is one of the `textures` of a material. As in the engines, its colours are not multiplied by alpha, so
        // three values without alpha (Compose with three inputs) can be read. It is not a picture to show. partial: the picture of one node (PictureKey).
        if (size is < 16 or > ProceduralPictureFile.MaximumSize || !double.IsFinite(time) || time < 0) throw new ArgumentOutOfRangeException(nameof(size));
        var kind = ProceduralResourceSchema.Name(node.Kind);
        if (kind is not ("ProceduralTexture" or "ProceduralMaterial")) throw new ArgumentException("Select a procedural texture or material.");
        using var until = PictureRepeats.Until(cancellation);
        var bytes = Convert.FromBase64String(partial ? PictureKey(node) : Key(node));
        // An example (Procedural.PictureExample): a white particle, so a material times its colour shows its own colour, at
        // half of a life of one second, so what follows the age is neither at its start nor gone, with the middle seed (0 to 1), so an offset by "seed - 0.5" is none. Its custom values are 0.
        var still = StillFlows(ProceduralPixelProgram.Recipe(node));
        using (var program = new ProceduralPixelEvaluator(bytes, [.5f, .5f, 1, .5f, 1, 1, 1, 1, .. new float[16]]))
        {
            ProceduralPixelEvaluator.SampleTexture sampler = (_, slot, u, v, rgbaPtr) =>
            {
                var tex = textures is not null && slot < (uint)textures.Count ? textures[(int)slot] : null;
                float r = 1, g = 1, b = 1, a = 1;
                if (tex is null && still.Contains((int)slot)) r = g = b = a = 0;
                if (tex is not null && tex.Width > 0 && tex.Height > 0)
                {
                    var fu = u - MathF.Floor(u);
                    var fv = v - MathF.Floor(v);
                    var px = Math.Clamp((int)(fu * tex.Width), 0, tex.Width - 1);
                    var py = Math.Clamp((int)(fv * tex.Height), 0, tex.Height - 1);
                    var idx = (py * tex.Width + px) * 4;
                    a = tex.Pixels[idx + 3] / 255f;
                    b = tex.Pixels[idx] / 255f;
                    g = tex.Pixels[idx + 1] / 255f;
                    r = tex.Pixels[idx + 2] / 255f;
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
            var screen = asInput ? null : new byte[pixels.Length];
            var (range, visible) = (0f, false);
            for (var y = 0; y < size; y++)
            {
                if (y % band == 0)
                {
                    cancellation.ThrowIfCancellationRequested();
                    program.Draw(size, size, y, Math.Min(band, size - y), time, drawn, samplerPtr);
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
                    var by = asInput ? 1 : alpha;
                    pixels[offset] = Channel(rgba[2] * by);
                    pixels[offset + 1] = Channel(rgba[1] * by);
                    pixels[offset + 2] = Channel(rgba[0] * by);
                    pixels[offset + 3] = Channel(alpha);
                    if (screen is null) continue;
                    for (var c = 0; c < 3; c++) screen[offset + 2 - c] = Channel(OnScreen(rgba[c]) * alpha);
                    screen[offset + 3] = pixels[offset + 3];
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
            return new(size, size, pixels, program.UsesTime) { ValueRange = data ? range : null, Screen = data ? null : screen };
        }
    }
    // #488: the flow of a fluid is only there while the effect plays. Without it nothing moves; white would be a flow of 1 metre a second.
    private static HashSet<int> StillFlows(ProceduralRecipe recipe)
    {
        var slots = new HashSet<int>();
        var seen = new HashSet<uint>();
        var open = new Stack<uint>(recipe.Operations.Where(op => op.Kind == ProceduralResourceSchema.DisplaceKind && op.Mode == ProceduralResourceSchema.DisplaceVelocity)
            .Select(op => ProceduralResourceSchema.PixelInput(op, 1)));
        while (open.TryPop(out var row))
        {
            if (row == 0 || !seen.Add(row)) continue;
            var op = recipe.Operations[row - 1];
            if (ProceduralResourceSchema.SamplesTexture(op.Kind)) slots.Add((int)op.Values[0]);
            for (var input = 0; input < ProceduralResourceSchema.PixelInputCount(op.Kind); ++input) open.Push(ProceduralResourceSchema.PixelInput(op, input));
        }
        return slots;
    }

    /// <summary>The program a picture is drawn from: two nodes with the same key have the same picture.</summary>
    public static string Key(GraphNodeSnapshot node) => ProceduralPixelProgram.Encode(node);
    /// <summary>
    /// The same for the small picture of one node. It runs only here, so it has the registers of a texture: the compiler
    /// need not look for a good order, which it would do for every node after every edit. With a node that only a material
    /// can have (the particle's values, texture slots, depth fade) it stays a material: Core refuses it as a texture.
    /// </summary>
    public static string PictureKey(GraphNodeSnapshot node)
    {
        var recipe = ProceduralPixelProgram.Recipe(node);
        return ProceduralPixelProgram.Encode(node, recipe, recipe.Operations.Any(op => ProceduralResourceSchema.IsMaterialOnly(op.Kind)) ? ProceduralResourceSchema.Name(node.Kind)! : "ProceduralTexture");
    }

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
        var values = new float[24];
        Array.Copy(particleColor, 0, values, 4, 4);
        using var program = new ProceduralPixelEvaluator(bytes, values);
        var rgba = new float[4];
        program.Sample(u, v, time, rgba);
        return rgba;
    }
    // A table: a picture for a file has millions of pixels.
    private static readonly float[] ScreenValues = [.. Enumerable.Range(0, 4096).Select(step => (float)RgbaColor.ToScreen(step / 4095d))];
    private static float OnScreen(float value) => ScreenValues[(int)MathF.Round(Math.Clamp(float.IsNaN(value) ? 0 : value, 0, 1) * 4095)];
    private static byte Channel(float value) => (byte)Math.Clamp((int)MathF.Round(Math.Clamp(value, 0, 1) * 255), 0, 255);
}
