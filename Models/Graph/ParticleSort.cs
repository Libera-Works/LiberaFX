using System.Text.Json;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #168 the order a Sprite or Model renderer draws its particles in (docs/design/particle-sort.md): None (simulation
/// order), View Depth or Distance from the Render View's camera (back to front), Oldest First or Youngest First.
/// The renderer's sortMode parameter becomes the package's "sortMode" next to "target"; absent means none. Core
/// (liberafx/LbParticleSort.h) owns the keys and the tie rule, so every engine draws the same sequence.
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

    /// <summary>The GPU kernel's mode number (0 none .. 4 youngest first), the order of <see cref="Modes"/>.</summary>
    public static uint Number(string? packageName) => packageName is null ? 0u
        : (uint)Modes.Select(mode => char.ToLowerInvariant(mode[0]) + mode[1..]).ToList().IndexOf(packageName);
}
