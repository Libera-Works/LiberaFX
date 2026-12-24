using System.Runtime.CompilerServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;

namespace LiberaFx.Services.Procedural;

/// <summary>
/// #391 (docs/design/target-renderers.md §4): whether a Procedural Texture's picture changes with time. Core decides
/// (libera_procedural_pixel_validate), as it does in the package. The answer needs a compiled program, so the editor asks in the
/// background; until then a texture keeps the answer it had before the edit.
/// </summary>
internal static class TextureMotion
{
    private static readonly object Gate = new();
    private static readonly ConditionalWeakTable<GraphSnapshot, StrongBox<bool>> Answers = [];
    private static readonly Dictionary<Guid, bool> Last = [];
    private static int _version;

    /// <summary>Another number when an answer is not the one that was given before it was known.</summary>
    public static int Version => Volatile.Read(ref _version);

    public static bool UsesTime(GraphNodeSnapshot texture)
    {
        if (texture.ChildGraph is not { } graph) return false;
        lock (Gate) return Answers.TryGetValue(graph, out var known) ? known.Value : Last.GetValueOrDefault(texture.Id);
    }

    /// <summary>Asks Core, unless this graph was asked already. Any thread.</summary>
    public static void Check(GraphNodeSnapshot texture)
    {
        if (texture.ChildGraph is not { } graph) return;
        lock (Gate) if (Answers.TryGetValue(graph, out _)) return;
        if (Ask(texture) is not { } moves) return;
        lock (Gate)
        {
            if (Last.GetValueOrDefault(texture.Id) != moves) _version++;
            Last[texture.Id] = moves;
            Answers.AddOrUpdate(graph, new(moves));
        }
    }

    /// <summary>Every texture of an effect, for an answer that cannot come later: export, the command line, MCP.</summary>
    public static void CheckAll(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
            if (ProceduralResourceSchema.Name(node.Kind) == "ProceduralTexture") Check(node);
            else if (node.ChildGraph is { } child) CheckAll(child);
    }

    // Null: there is no answer. A graph that is not complete is told by the preview and by the compiler.
    private static bool? Ask(GraphNodeSnapshot texture)
    {
        if (!PreviewNativeLibrary.TryResolveLibraryPath(out _, out _)) return null;
        try
        {
            using var program = new ProceduralPixelEvaluator(Convert.FromBase64String(ProceduralPixelProgram.Encode(PictureLineBinding.WithDrawnLines(texture))),
                new float[ProceduralPixelEvaluator.ParticleValues]);
            return program.UsesTime;
        }
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or ArgumentException or FormatException or DllNotFoundException or EntryPointNotFoundException) { return null; }
    }
}
