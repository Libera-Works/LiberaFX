using LiberaFx.Models.Appearance;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

// #180: the Effect node card: its source file, revision, update state, lock, Update, Make Unique, Open.
public sealed partial class NodePropertiesPaneViewModel
{
    private EffectNodeAssets.EffectStatus? _effectStatus;
    private IRelayCommand? _updateEffectCommand, _toggleEffectLockCommand, _makeEffectUniqueCommand, _openEffectCommand;

    public bool IsEffectNode => _node?.IsEffectNode == true && !IsInspectingContainingSpawnable;
    public bool CanEditEffect => IsEffectNode && !IsPinned;
    public string EffectSource => _effectStatus?.FullPath ?? _node?.EffectLink?.Path ?? string.Empty;
    public string EffectRevision => _node?.EffectLink is { } link
        ? LocalizationService.Shared.Get("Effect.Revision", link.Revision[..Math.Min(8, link.Revision.Length)]) : string.Empty;
    public bool IsEffectLocked => _node?.EffectLink?.Locked == true;
    public EditorIcon EffectLockIcon => IsEffectLocked ? EditorIcon.Lock : EditorIcon.Unlock;
    public string EffectLockHint => LocalizationService.Shared.Get(IsEffectLocked ? "Effect.UnlockHint" : "Effect.LockHint");
    public bool EffectHasUpdate => _effectStatus is { UpdateAvailable: true };
    public string EffectStatusText => LocalizationService.Shared.Get(
        _effectStatus is null ? "Effect.Status.Unknown" :
        _effectStatus.Missing ? "Effect.Status.Missing" :
        _effectStatus.UpdateAvailable ? (IsEffectLocked ? "Effect.Status.UpdateLocked" : "Effect.Status.Update") :
        IsEffectLocked ? "Effect.Status.Locked" : "Effect.Status.Current");

    public IRelayCommand UpdateEffectCommand => _updateEffectCommand ??= new RelayCommand(
        () => RunEffectAction(node => _graph.RefreshEffectNodes(node.Id)), () => CanEditEffect && EffectHasUpdate);
    public IRelayCommand ToggleEffectLockCommand => _toggleEffectLockCommand ??= new RelayCommand(
        () => RunEffectAction(node => _graph.SetEffectLocked(node.Id, !IsEffectLocked)), () => CanEditEffect);
    public IRelayCommand MakeEffectUniqueCommand => _makeEffectUniqueCommand ??= new RelayCommand(
        () => RunEffectAction(node => _graph.MakeEffectUnique(node.Id)), () => CanEditEffect);
    public IRelayCommand OpenEffectCommand => _openEffectCommand ??= new RelayCommand(
        () => RunEffectAction(node => _graph.OpenEffectFile(node)), () => IsEffectNode && _effectStatus is { Missing: false });

    private void RunEffectAction(Action<GraphNodeViewModel> action)
    {
        if (_node is not { } node) return;
        try { action(node); }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException or IOException or UnauthorizedAccessException)
        {
            _graph.ReportStatus(ex.Message);
        }
        RefreshEffectState();
    }

    private void RefreshEffectState()
    {
        _effectStatus = null;
        if (_node is { IsEffectNode: true } node)
        {
            try { _effectStatus = _graph.EffectStatuses().FirstOrDefault(item => item.NodeId == node.Id); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { }
        }
        OnPropertyChanged(nameof(IsEffectNode));
        OnPropertyChanged(nameof(CanManageGroup));
        OnPropertyChanged(nameof(CanEditEffect));
        OnPropertyChanged(nameof(EffectSource));
        OnPropertyChanged(nameof(EffectRevision));
        OnPropertyChanged(nameof(IsEffectLocked));
        OnPropertyChanged(nameof(EffectLockIcon));
        OnPropertyChanged(nameof(EffectLockHint));
        OnPropertyChanged(nameof(EffectHasUpdate));
        OnPropertyChanged(nameof(EffectStatusText));
        UpdateEffectCommand.NotifyCanExecuteChanged();
        ToggleEffectLockCommand.NotifyCanExecuteChanged();
        MakeEffectUniqueCommand.NotifyCanExecuteChanged();
        OpenEffectCommand.NotifyCanExecuteChanged();
    }
}
