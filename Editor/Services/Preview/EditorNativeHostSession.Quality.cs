namespace LiberaFx.Services.Preview;

// #146 / #231: the quality tier the editor's native host plays at (0 Low .. 4 Cinematic; liberafx/engine/Host/LbHostSignalContext.h).
// Scalability nodes read it, and rows set to Stop stop at the tiers they are off at (docs/design/quality-lod.md §8.1).
public sealed partial class EditorNativeHostSession
{
    public void SetQualityTier(int tier)
    {
        ObjectDisposedException.ThrowIf(_disposed, this);
        if (tier is < 0 or > 4) throw new ArgumentOutOfRangeException(nameof(tier), "Quality tiers are 0..4.");
        // Availability Known (1), source HostPolicy (0): the game's tier, as an engine passes it.
        Check(Fn<SetQuality>("libera_spawnable_host_set_quality")(_handle, 1, (byte)tier, 0, (ulong)++_qualitySerial));
    }

    private ulong _qualitySerial;
    private delegate int SetQuality(ulong handle, byte availability, byte tier, byte source, ulong frameSerial);
}
