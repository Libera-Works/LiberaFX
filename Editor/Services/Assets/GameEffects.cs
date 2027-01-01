using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

/// <summary>Simple building blocks by the words of a game. Each is a project file in Samples/Templates, made for its usual length and colours;
/// another length or theme is set at the cards that hold them.</summary>
public static class GameEffects
{
    public static IReadOnlyList<string> Names { get; } =
        ["HitImpact", "HitSlash", "FireMagic", "MagicCircle", "DarkMagic", "LightMagic", "HealingMagic",
         "DustPuff", "Explosion", "Rain", "Snow", "Lightning"];

    public static double DefaultDuration(string archetype) => archetype switch
    { "Rain" => 2, "Snow" => 12, "Lightning" => 1, "HitImpact" or "HitSlash" => .3, "Explosion" => .7, _ => 2 };

    private static string DefaultTheme(string archetype) => archetype switch
    { "FireMagic" or "Explosion" => "fire", "DarkMagic" => "dark", "HealingMagic" => "heal", "DustPuff" => "earth", "Rain" or "Snow" => "ice", _ => "light" };

    /// <summary>Lightning is the painted strike of the sample LightningStrikeToon: drawings with a rhythm and colours of their own, so duration and theme do not change it.</summary>
    public static bool HasItsOwnLook(string archetype) => archetype == "Lightning";

    public static GraphSnapshot Create(string archetype, double duration = 1, string theme = "auto")
    {
        if (!Names.Contains(archetype, StringComparer.Ordinal) || !double.IsFinite(duration) || duration is < .05 or > 30)
            throw new ArgumentException("Choose a supported effect template and a duration from 0.05 to 30 seconds.");
        if (HasItsOwnLook(archetype)) return BundledSamples.Open("LightningStrikeToon");
        var palette = theme == "auto" ? DefaultTheme(archetype) : theme;
        double[] rgb = palette switch
        {
            "fire" => [2, .35, .03], "dark" => [.65, .08, 1.4], "heal" => [.2, 1.8, .5],
            "light" => [1.8, 1.5, .55], "ice" => [.15, .6, 1.8],
            "earth" => [.55, .38, .2],
            _ => throw new ArgumentException("Theme must be auto, fire, dark, heal, light, ice or earth.")
        };
        return Visit(BundledSamples.Read("Samples/Templates", archetype));

        GraphSnapshot Visit(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(Change)] };
        GraphNodeSnapshot Change(GraphNodeSnapshot node)
        {
            if (node.ChildGraph is { } child) node = node with { ChildGraph = Visit(child) };
            return node.Kind.Value switch
            {
                "LifeTime" => With(node, ("seconds", duration)),
                "Float" when node.Name == "Particle lifetime" => With(node, ("value", duration)),
                "Divide" when node.Parameters?.Any(value => value.Id == "b") == true => With(node, ("b", duration)), // the fade of a Direct Draw
                "ComposeVector4" => With(node, ("r", rgb[0]), ("g", rgb[1]), ("b", rgb[2])),
                _ when node.Name == "Initial tint" => With(node, ("value", new[] { rgb[0], rgb[1], rgb[2], 1 })),
                "Comment" when node.Parameters?.FirstOrDefault(value => value.Id == "text")?.Value.GetString() is { } text =>
                    With(node, ("text", text.Replace($" · {DefaultTheme(archetype)} · ", $" · {palette} · ", StringComparison.Ordinal))),
                _ => node
            };
        }
    }

    private static GraphNodeSnapshot With(GraphNodeSnapshot node, params (string Id, object Value)[] values) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Select(old => values.FirstOrDefault(value => value.Id == old.Id) is { Id: not null } found
            ? old with { Value = JsonSerializer.SerializeToElement(found.Value) } : old)]
    };
}
