using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Preview;

/// <summary>#263: the warnings the editor shows for the statistics an engine sends about the previewed effect, so the
/// author sees a limit while building the effect instead of in the engine's log.</summary>
public static class PreviewStatisticsWarnings
{
    /// <summary>The default of .lfxprofile signalValuesPerFrame, used when the engine does not send its limit.</summary>
    public const ulong DefaultSignalValuesPerFrame = 256;

    public static string? Describe(PreviewPeer peer)
    {
        if (peer.Statistics is not { } statistics ||
            !statistics.Counters.TryGetValue("signalValueRejects", out var rejects) || rejects == 0) return null;
        var limit = statistics.Limits.TryGetValue("signalValuesPerFrame", out var value) ? value : DefaultSignalValuesPerFrame;
        var engine = peer.ViewerName ?? peer.Engine ?? peer.ClientId.ToString("D")[..8];
        return LocalizationService.Shared.Get("Connections.SignalValueRejects", engine, rejects, limit);
    }

    /// <summary>Every connected engine's warnings, one line each; empty when there is none.</summary>
    public static string Summary(IEnumerable<PreviewPeer> peers) =>
        string.Join(Environment.NewLine, peers.Select(Describe).OfType<string>());
}
