namespace LiberaFx.ViewModels.Graph;

public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>#445: the node an error came from, with the groups around it.</summary>
    internal IReadOnlySet<Guid> FailedNodes { get; private set; } = new HashSet<Guid>();
    /// <summary>#352: how often each Output Signal was sent, and which were sent since the report before.</summary>
    internal IReadOnlyDictionary<Guid, ulong> SentSignals { get; private set; } = new Dictionary<Guid, ulong>();
    internal IReadOnlySet<Guid> JustSentSignals { get; private set; } = new HashSet<Guid>();

    internal void SetPreviewReport(HashSet<Guid> failed, IReadOnlyDictionary<Guid, ulong> sent, HashSet<Guid> justSent)
    {
        if (FailedNodes.SetEquals(failed) && JustSentSignals.SetEquals(justSent) && SentSignals.Count == sent.Count &&
            sent.All(item => SentSignals.TryGetValue(item.Key, out var count) && count == item.Value)) return;
        (FailedNodes, SentSignals, JustSentSignals) = (failed, sent, justSent);
        OnPropertyChanged(nameof(FailedNodes));
    }
}
