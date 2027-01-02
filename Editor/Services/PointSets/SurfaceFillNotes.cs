using System.Runtime.InteropServices;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.Native;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.PointSets;

/// <summary>
/// #651 What a card says quietly about its Fill: a line that makes no hole, one that is not closed, lines that make no surface. Core fills the
/// lines as the effect does, and only for that; the triangles are thrown away.
/// </summary>
internal static class SurfaceFillNotes
{
    /// <param name="Card">The card that shows the note: the model, or the Fill itself in the graph of a model.</param>
    public sealed record Request(Guid Card, string Name, IReadOnlyList<string> PointSets, GeometryFill Fill);

    /// <summary>Knots of 16 floats, for each line its knots and whether it is closed, for each set its lines and its type.</summary>
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int Preview(float[] knots, uint count, uint[] stripKnots, byte[] stripClosed, uint strips, uint[] setStrips, uint[] setTypes, uint sets, uint everyInnerLine, float precision, float distance, uint[] result);

    private const uint Ok = 0, TooMany = 3, NoSurface = 4; // LIBERA_FILL_*

    /// <summary>The Fills that the cards of a level show: those in its models, and its own when it is the graph of a model.</summary>
    public static Request[] In(GraphSnapshot level) =>
    [
        .. level.Nodes.Where(node => ProceduralGraph.IsModel(node.Kind) && node.ChildGraph is not null)
            .SelectMany(model => Fills(model.ChildGraph!).Select(fill => fill with { Card = model.Id })),
        .. Fills(level)
    ];

    private static IEnumerable<Request> Fills(GraphSnapshot graph) =>
        from node in ProceduralGeometryGraph.PointSetReaders(graph)
        where node.Kind.Value == ProceduralGeometryGraph.FillKind
        let mesh = ProceduralGeometryGraph.FillOf(node)
        where mesh is { Fill: not null, PointSet.Length: > 0 }
        select new Request(node.Id, node.Name, [mesh.PointSet, .. mesh.More.Select(set => set.Name)], mesh.Fill!);

    /// <summary>The note of each Fill that has one. <paramref name="document"/> has the lines.</summary>
    public static (Guid Card, string Note)[] Of(GraphSnapshot document, IReadOnlyList<Request> requests) =>
        [.. from request in requests let note = Of(document, request) where note is not null select (request.Card, note)];

    public static string? Of(GraphSnapshot document, Request request)
    {
        try
        {
            var curves = ReferencedPointSets.CurvesOf(document, request.PointSets);
            return curves.All(curve => curve is not null) ? Say(request, Ask(curves!, request.Fill)) : null;
        }
        // The export says what is wrong with the lines. Without the native library nothing is known.
        catch (Exception error) when (error is InvalidDataException or InvalidOperationException or DllNotFoundException or EntryPointNotFoundException) { return null; }
    }

    private static string? Say(Request request, uint[] found)
    {
        string Text(string key) => LocalizationService.Shared.Get("Procedural." + key, request.Name);
        if (found[0] != Ok) return found[0] switch { TooMany => Text("FillTooMany"), NoSurface => Text("FillNothing"), _ => null };
        string[] notes = [.. found[1] > 0 ? [Text("FillOpen")] : Array.Empty<string>(), .. found[2] > 0 ? [Text("FillHidden")] : Array.Empty<string>()];
        return notes.Length > 0 ? string.Join(Environment.NewLine, notes) : null;
    }

    /// <summary>What is wrong, lines that were joined, inner lines without a hole, points, triangles (libera_point_set_fill_preview).</summary>
    internal static uint[] Ask(IReadOnlyList<ProceduralCurve> curves, GeometryFill fill)
    {
        var sets = curves.Select(curve => curve.Strips ?? [(curve.KnotCount, curve.Closed)]).ToArray();
        var strips = sets.SelectMany(set => set).ToArray();
        var result = new uint[5];
        var status = CoreLibrary.Function<Preview>("libera_point_set_fill_preview")([.. curves.SelectMany(curve => curve.Knots)], (uint)curves.Sum(curve => curve.KnotCount), [.. strips.Select(strip => (uint)strip.Knots)],
            [.. curves.SelectMany(Flags)], (uint)strips.Length,
            [.. sets.Select(set => (uint)set.Count)], [.. curves.Select(curve => (uint)curve.Type)], (uint)curves.Count, fill.EveryInnerLine ? 1u : 0u, fill.Precision, fill.RuleDistance, result);
        return status == 0 ? result : throw new InvalidDataException($"The lines cannot be filled (result {status}).");

        // A byte for each strip: 1 closed, 2 a part begins with it (LIBERA_FILL_STRIP_*).
        static IEnumerable<byte> Flags(ProceduralCurve curve)
        {
            var starts = new HashSet<int>();
            var first = 0;
            foreach (var strips in curve.Parts?.Strips ?? [])
            {
                starts.Add(first);
                first += strips;
            }
            return (curve.Strips ?? [(curve.KnotCount, curve.Closed)]).Select((strip, index) => (byte)((strip.Closed ? 1 : 0) | (starts.Contains(index) ? 2 : 0)));
        }
    }
}
