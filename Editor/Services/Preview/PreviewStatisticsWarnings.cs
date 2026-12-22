using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Preview;

/// <summary>#263: the warnings the editor shows for the statistics an engine sends about the previewed effect, so the
/// author sees a limit while building the effect instead of in the engine's log.</summary>
public static class PreviewStatisticsWarnings
{
    /// <summary>The default of .lfxprofile signalValuesPerFrame, used when the engine does not send its limit.</summary>
    public const ulong DefaultSignalValuesPerFrame = 256;

    /// <summary>Core's kLbMaxInstancesPerGroup: a setting can only make the limit lower.</summary>
    public const ulong MaxInstancesPerGroup = 4096;

    /// <summary>One line per warning; null when there is none.</summary>
    public static string? Describe(PreviewPeer peer)
    {
        if (peer.Statistics is not { } statistics) return null;
        var engine = peer.ViewerName ?? peer.Engine ?? peer.ClientId.ToString("D")[..8];
        var lines = new List<string>();
        if (statistics.Counters.TryGetValue("signalValueRejects", out var rejects) && rejects != 0)
            lines.Add(LocalizationService.Shared.Get("Connections.SignalValueRejects", engine, rejects,
                statistics.Limits.TryGetValue("signalValuesPerFrame", out var value) ? value : DefaultSignalValuesPerFrame));
        // #376: a Spawnable Group at its limit.
        foreach (var group in statistics.Groups.Where(group => group.Rejected != 0))
            lines.Add(LocalizationService.Shared.Get(
                group.Memory ? "Connections.GroupMemoryRejects" :
                group.Limit < MaxInstancesPerGroup ? "Connections.GroupInstanceRejects" : "Connections.GroupInstanceRejectsMost", engine, group.Rejected,
                group.Name.Length == 0 ? group.Id.ToString("D") : group.Name, group.Memory ? group.Limit / 1024 : group.Limit));
        return lines.Count == 0 ? null : string.Join(Environment.NewLine, lines);
    }

    /// <summary>Every connected engine's warnings, one line per warning; empty when there is none.</summary>
    public static string Summary(IEnumerable<PreviewPeer> peers) =>
        string.Join(Environment.NewLine, peers.Select(Describe).OfType<string>());
}
