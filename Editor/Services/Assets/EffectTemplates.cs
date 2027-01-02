using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

/// <summary>What <b>File → New from template</b> offers: finished effects among the samples, one burst of a single particle system
/// to learn with (first-hit.md), and two figures whose points a text places (code-node.md). The names are in the translations as Template.&lt;name&gt;.</summary>
public static class EffectTemplates
{
    public const string Burst = "Burst";

    private static readonly (string Name, Func<GraphSnapshot> Effect)[] Items =
    [
        (Burst, () => GameEffects.Create("HitImpact", GameEffects.DefaultDuration("HitImpact"))),
        ("Hit", Sample("HitMarkBasic")), ("FireHit", Sample("HitMarkFire")), ("CriticalHit", Sample("HitMarkCritical")),
        ("Explosion", Sample("ReferenceExplosion")),
        ("Fire", Sample("ReferenceFire")), ("MagicCircle", Sample("ReferenceMagicCircle")), ("Aura", Sample("ReferenceAura")),
        ("Lightning", Sample("LightningStrikeToon")), ("Rain", Sample("WeatherRain")), ("Snow", Sample("WeatherSnow")),
        ("FigureDots", Template("FigureDots")), ("FigureLines", Template("FigureLines"))
    ];

    private static Func<GraphSnapshot> Sample(string name) => () => BundledSamples.Open(name);

    private static Func<GraphSnapshot> Template(string name) => () => BundledSamples.Read("Samples/Templates", name);

    public static IReadOnlyList<string> Names { get; } = [.. Items.Select(item => item.Name)];

    /// <summary>Each document has ids of its own: random numbers come from them, so two effects of one template do not play alike.</summary>
    public static GraphSnapshot Create(string name) =>
        GroupCompilationResolver.Clone(Items.Single(item => item.Name == name).Effect(), Guid.NewGuid(), out _);
}
