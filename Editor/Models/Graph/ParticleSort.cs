using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #168 the order a Sprite or Model renderer draws its particles in (docs/design/particle-sort.md): None (simulation
/// order), View Depth or Distance from the Render View's camera (back to front), Oldest First or Youngest First.
/// The renderer's sortMode parameter becomes the package's "sortMode" next to "target"; absent means none. Core
/// (liberafx/engine/Particles/LbParticleSort.h) owns the keys and the tie rule, so every engine draws the same sequence.
/// </summary>
public static class ParticleSort
{
    public const string ParameterId = "sortMode";
    public const string None = "None";
    public static readonly IReadOnlyList<string> Modes = [None, "ViewDepth", "Distance", "OldestFirst", "YoungestFirst"];

    /// <summary>The package name of the renderer's Sort Mode, or null for None. An unknown mode is a compile error.</summary>
    public static string? Resolve(GraphNodeSnapshot renderer)
    {
        var value = renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == ParameterId)?.Value;
        var mode = value is { ValueKind: JsonValueKind.String } text ? text.GetString() : None;
        if (string.IsNullOrEmpty(mode) || mode == None) return null;
        if (!Modes.Contains(mode))
            throw new InvalidDataException($"Renderer '{renderer.Name}' (node {renderer.Id:D}) has sort mode '{mode}'; " +
                $"use {string.Join(", ", Modes)}.");
        return char.ToLowerInvariant(mode[0]) + mode[1..];
    }

    /// <summary>#226 how the renderer sorts (particle-sort-methods.md): Exact, Cells or Buckets, with the cells per axis
    /// (2-8) or buckets (16-512). Only View Depth and Distance take an approximate method.</summary>
    public const string MethodParameterId = "sortMethod", CellsParameterId = "sortCells", BucketsParameterId = "sortBuckets";
    public const string Exact = "Exact", Cells = "Cells", Buckets = "Buckets";
    public static readonly IReadOnlyList<string> Methods = [Exact, Cells, Buckets];
    public const int DefaultCells = 4, MinCells = 2, MaxCells = 8, DefaultBuckets = 128, MinBuckets = 16, MaxBuckets = 512;

    /// <summary>True when the mode can take Cells or Buckets.</summary>
    public static bool TakesMethod(string? mode) => mode is "ViewDepth" or "Distance";

    /// <summary>The package "sortMethod" (cells / buckets) or null for Exact (and for modes that are always exact).</summary>
    public static string? Method(GraphNodeSnapshot renderer)
    {
        var method = Text(renderer, MethodParameterId) ?? Exact;
        if (!Methods.Contains(method))
            throw new InvalidDataException($"Renderer '{renderer.Name}' (node {renderer.Id:D}) has sort method '{method}'; " +
                $"use {string.Join(", ", Methods)}.");
        if (method == Exact || !TakesMethod(Text(renderer, ParameterId))) return null;
        return method == Cells ? "cells" : "buckets";
    }

    /// <summary>The package "sortResolution": cells per axis or buckets, null for Exact. Out of range is a compile error.</summary>
    public static uint? Resolution(GraphNodeSnapshot renderer)
    {
        var method = Method(renderer);
        if (method is null) return null;
        var (id, fallback, min, max) = method == "cells"
            ? (CellsParameterId, DefaultCells, MinCells, MaxCells) : (BucketsParameterId, DefaultBuckets, MinBuckets, MaxBuckets);
        var value = renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value;
        var number = value is { ValueKind: JsonValueKind.Number } n && n.TryGetDouble(out var d) ? d : fallback;
        if (number != Math.Floor(number) || number < min || number > max)
            throw new InvalidDataException($"Renderer '{renderer.Name}' (node {renderer.Id:D}): {(method == "cells" ? "cells per axis" : "buckets")} " +
                $"must be a whole number from {min} to {max}.");
        return (uint)number;
    }

    private static string? Text(GraphNodeSnapshot renderer, string id) =>
        renderer.Parameters?.FirstOrDefault(parameter => parameter.Id == id)?.Value is { ValueKind: JsonValueKind.String } text
            ? text.GetString() : null;

    /// <summary>The GPU kernel's mode number (0 none .. 4 youngest first), the order of <see cref="Modes"/>.</summary>
    public static uint Number(string? packageName) => packageName is null ? 0u
        : (uint)Modes.Select(mode => char.ToLowerInvariant(mode[0]) + mode[1..]).ToList().IndexOf(packageName);
}
