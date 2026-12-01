namespace LiberaFx.Models.Graph;

public sealed record ParticleFeatureAvailability(bool Authoring, bool Compilation, bool Playback);

public static class ParticleAuthoringCapabilities
{
    public static ParticleFeatureAvailability TrailChain { get; } = new(false, false, false);
    public static bool TrailChainAvailable => TrailChain is { Authoring: true, Compilation: true, Playback: true };
}
