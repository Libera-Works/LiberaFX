using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

/// <summary>What <b>File → New from template</b> offers: finished effects among the samples, and one burst of a single particle system
/// to learn with (first-hit.md). The names are in the translations as Template.&lt;name&gt;.</summary>
public static class EffectTemplates
{
    public const string Burst = "Burst";

    private static readonly (string Name, string? Sample)[] Items =
    [
        (Burst, null),
        ("Hit", ParticleSamples.HitMarkName), ("FireHit", ParticleSamples.HitMarkFireName), ("CriticalHit", ParticleSamples.HitMarkCriticalName),
        ("Explosion", "ReferenceExplosion"),
        ("Fire", "ReferenceFire"), ("MagicCircle", "ReferenceMagicCircle"), ("Aura", "ReferenceAura"),
        ("Lightning", ParticleSamples.LightningStrikeToonName), ("Rain", "WeatherRain"), ("Snow", "WeatherSnow")
    ];

    public static IReadOnlyList<string> Names { get; } = [.. Items.Select(item => item.Name)];

    public static GraphSnapshot Create(string name) =>
        Items.Single(item => item.Name == name).Sample is { } sample ? ParticleSamples.ForDocument(sample)
            : GameEffectTemplates.Create("HitImpact", GameEffectTemplates.DefaultDuration("HitImpact"));
}
