using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Assets;

/// <summary>What <b>File → New from template</b> offers: finished effects among the samples, and one burst of a single particle system
/// to learn with (first-hit.md). The names are in the translations as Template.&lt;name&gt;.</summary>
public static class EffectTemplates
{
    public const string Burst = "Burst";

    private static readonly (string Name, string? Sample)[] Items =
    [
        (Burst, null),
        ("Hit", "HitMarkBasic"), ("FireHit", "HitMarkFire"), ("CriticalHit", "HitMarkCritical"),
        ("Explosion", "ReferenceExplosion"),
        ("Fire", "ReferenceFire"), ("MagicCircle", "ReferenceMagicCircle"), ("Aura", "ReferenceAura"),
        ("Lightning", "LightningStrikeToon"), ("Rain", "WeatherRain"), ("Snow", "WeatherSnow")
    ];

    public static IReadOnlyList<string> Names { get; } = [.. Items.Select(item => item.Name)];

    /// <summary>Each document has ids of its own: random numbers come from them, so two effects of one template do not play alike.</summary>
    public static GraphSnapshot Create(string name) => GroupCompilationResolver.Clone(Items.Single(item => item.Name == name).Sample is { } sample
        ? BundledSamples.Open(sample) : GameEffects.Create("HitImpact", GameEffects.DefaultDuration("HitImpact")), Guid.NewGuid(), out _);
}
