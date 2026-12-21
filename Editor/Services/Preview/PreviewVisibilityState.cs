namespace LiberaFx.Services.Preview;

public sealed class PreviewVisibilityState
{
    private readonly HashSet<Guid> _muted = [];
    private readonly HashSet<Guid> _solo = [];

    public event EventHandler? Changed;

    public bool HasActiveFilter => _muted.Count > 0 || _solo.Count > 0;
    public IReadOnlySet<Guid> MutedSnapshot => _muted.ToHashSet();
    public IReadOnlySet<Guid> SoloSnapshot => _solo.ToHashSet();

    public bool IsMuted(Guid nodeId) => _muted.Contains(nodeId);
    public bool IsSolo(Guid nodeId) => _solo.Contains(nodeId);

    public void ToggleMute(Guid nodeId)
    {
        if (!_muted.Add(nodeId)) _muted.Remove(nodeId);
        Changed?.Invoke(this, EventArgs.Empty);
    }

    public void ToggleSolo(Guid nodeId)
    {
        if (!_solo.Add(nodeId)) _solo.Remove(nodeId);
        Changed?.Invoke(this, EventArgs.Empty);
    }

    public void Clear()
    {
        if (_muted.Count == 0 && _solo.Count == 0) return;
        _muted.Clear();
        _solo.Clear();
        Changed?.Invoke(this, EventArgs.Empty);
    }
}
