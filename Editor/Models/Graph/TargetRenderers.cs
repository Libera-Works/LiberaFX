using System.Text.Json.Serialization;

namespace LiberaFx.Models.Graph;

/// <summary>
/// A renderer the project is made for: "engine id/renderer id" of an engine definition. In the file it is an object,
/// { "id": "…", "featureLevel": 1 }. The level is there only when the project chose another one than the definition.
/// </summary>
public sealed record TargetRenderer(string Id, [property: JsonPropertyName("featureLevel")] int? LiberaFeatureLevel = null);

/// <summary>A renderer of an installed engine (<paramref name="Renderer"/> is set), or an id in the project's list that no engine definition here knows.</summary>
public sealed record TargetRendererChoice(string Id, bool Used, EngineDefinition? Engine = null, EngineRenderer? Renderer = null, int? OwnFeatureLevel = null)
{
    /// <summary>The project's own level, else the definition's; null while the renderer is not installed and the project says nothing.</summary>
    public int? LiberaFeatureLevel => OwnFeatureLevel ?? Renderer?.LiberaFeatureLevel;

    /// <summary>The engine's name and the renderer's; the id itself while its engine is not installed.</summary>
    public string Name => Engine is null || Renderer is null ? Id : $"{Engine.DisplayName} {Renderer.Name}";

    /// <summary>What the definition does not answer for this renderer.</summary>
    public IReadOnlyList<EngineFeature> NotChecked => Renderer is not { } renderer ? []
        : EngineFeatures.All.Where(feature => renderer.Support(feature.Id).Is == EngineFeatureSupport.NotKnown).ToArray();
}

/// <summary>
/// #391 (docs/design/target-renderers.md §3): the renderers a game can run with, chosen in the project settings
/// ("targetRenderers"). An id that no definition on this PC knows stays in the file: another member of the team has that engine.
/// This code names no engine and no renderer (EngineRendererTests); what it knows about them is in the engine definitions.
/// </summary>
public static class TargetRenderers
{
    public const int Maximum = 256;

    /// <summary>What a new project starts with: the renderer that each engine definition calls the usual one.</summary>
    public static IReadOnlyList<TargetRenderer> NewProject =>
        [.. EngineTargets.Definitions.SelectMany(engine => engine.Renderers!.Where(renderer => renderer.Usual).Select(renderer => new TargetRenderer(Id(engine, renderer))))];

    /// <summary>The active project's list; empty = nothing is checked.</summary>
    public static IReadOnlyList<TargetRenderer> Current { get; set; } = [];

    private static string Id(EngineDefinition engine, EngineRenderer renderer) => $"{engine.Id}/{renderer.Id}";

    /// <summary>Checks the form only: that an engine is not installed is no reason to refuse the file.</summary>
    public static void Validate(IReadOnlyList<TargetRenderer>? renderers)
    {
        if (renderers is null) return;
        if (renderers.Count > Maximum) throw new InvalidDataException($"\"targetRenderers\" has {renderers.Count} entries; at most {Maximum} are possible.");
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var entry in renderers)
        {
            if (entry?.Id?.Split('/') is not [var engine, var renderer] || !EngineTargets.IsName(engine) || !EngineTargets.IsName(renderer))
                throw new InvalidDataException($"\"targetRenderers\": '{entry?.Id}' is not a renderer. Each entry has an \"id\": the engine's id, '/', and the renderer's id.");
            if (entry.LiberaFeatureLevel is { } level && !LiberaFeatureLevels.IsValid(level))
                throw new InvalidDataException($"\"targetRenderers\", '{entry.Id}': \"featureLevel\" is 1 (minimal), 2 (reduced) or 3 (full), not {level}.");
            if (!seen.Add(entry.Id)) throw new InvalidDataException($"\"targetRenderers\" lists '{entry.Id}' twice.");
        }
    }

    /// <summary>Every renderer of the installed engines in the definitions' order, then the ids of the list that none of them has.</summary>
    public static IReadOnlyList<TargetRendererChoice> Choices(IReadOnlyList<TargetRenderer> used)
    {
        var levels = used.ToDictionary(entry => entry.Id, entry => entry.LiberaFeatureLevel, StringComparer.Ordinal);
        var known = EngineTargets.Definitions.SelectMany(engine => engine.Renderers!.Select(renderer =>
            new TargetRendererChoice(Id(engine, renderer), levels.ContainsKey(Id(engine, renderer)), engine, renderer, levels.GetValueOrDefault(Id(engine, renderer))))).ToList();
        return [.. known, .. levels.Keys.Except(known.Select(choice => choice.Id)).Order(StringComparer.Ordinal).Select(id => new TargetRendererChoice(id, true, OwnFeatureLevel: levels[id]))];
    }

    /// <summary>The list with this level for one of its renderers. The definition's own level is not saved, so the project follows it when it changes.</summary>
    public static IReadOnlyList<TargetRenderer> WithFeatureLevel(IReadOnlyList<TargetRenderer> list, string id, int level) =>
        [.. list.Select(entry => entry.Id != id ? entry : entry with { LiberaFeatureLevel = Choices([new(id)]).Single(choice => choice.Id == id).LiberaFeatureLevel == level ? null : level })];

    /// <summary>The list with exactly these ids: one that it had keeps its level.</summary>
    public static IReadOnlyList<TargetRenderer> With(IReadOnlyList<TargetRenderer> list, IEnumerable<string> ids) =>
        [.. ids.Distinct(StringComparer.Ordinal).Select(id => list.FirstOrDefault(entry => entry.Id == id) ?? new TargetRenderer(id))];

    /// <summary>
    /// The list that a text names: ids with commas between them, id=1, id=2 or id=3 with a Feature Level. A renderer of <paramref name="before"/>
    /// keeps its level; an id that is neither installed nor in <paramref name="before"/> is refused as a slip of the pen.
    /// </summary>
    public static IReadOnlyList<TargetRenderer> Read(string text, IReadOnlyList<TargetRenderer> before)
    {
        var ids = new List<string>();
        var levels = new Dictionary<string, int>(StringComparer.Ordinal);
        foreach (var part in text.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
        {
            var pair = part.Split('=', 2, StringSplitOptions.TrimEntries);
            ids.Add(pair[0]);
            if (pair.Length == 1) continue;
            if (!int.TryParse(pair[1], out var level) || !LiberaFeatureLevels.IsValid(level)) throw new InvalidDataException($"'{part}': a Feature Level is 1 (minimal), 2 (reduced) or 3 (full).");
            levels[pair[0]] = level;
        }
        var known = Choices(before).Select(choice => choice.Id).ToArray();
        if (ids.Except(known).ToArray() is { Length: > 0 } wrong) throw new InvalidDataException($"Not a renderer: {string.Join(", ", wrong)}. Known: {string.Join(", ", known)}.");
        return levels.Aggregate(With(before, ids), (list, item) => WithFeatureLevel(list, item.Key, item.Value));
    }

    /// <summary>By id, so that the same choice gives the same file on every PC, whichever engines it knows.</summary>
    public static IReadOnlyList<TargetRenderer> Sorted(IReadOnlyList<TargetRenderer> list) => [.. list.OrderBy(entry => entry.Id, StringComparer.Ordinal)];

    /// <summary>The checked renderers that judge an effect: those of its own target engines.</summary>
    public static IReadOnlyList<TargetRendererChoice> For(IReadOnlyList<string> engines) =>
        [.. Choices(Current).Where(choice => choice.Used && choice.Engine is { } engine && engines.Contains(engine.Id))];
}
