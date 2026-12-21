using CommunityToolkit.Mvvm.Input;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Panels;

// #180/#184: the Effect node card: its source file, whether it is found and current, Update, Make Unique, Open.
public sealed partial class NodePropertiesPaneViewModel
{
    private EffectNodeAssets.EffectStatus? _effectStatus;
    private IRelayCommand? _updateEffectCommand, _makeEffectUniqueCommand, _openEffectCommand;

    public bool IsEffectNode => _node?.IsEffectNode == true && !IsInspectingContainingSpawnable;
    public bool CanEditEffect => IsEffectNode && !IsPinned;
    public string EffectSource => _effectStatus?.FullPath ?? _node?.EffectLink?.Path ?? string.Empty;
    public string EffectRevision => _node?.EffectLink is { Revision: { Length: > 0 } revision }
        ? LocalizationService.Shared.Get("Effect.Revision", revision[..Math.Min(8, revision.Length)]) : string.Empty;
    public bool EffectHasUpdate => _effectStatus is { UpdateAvailable: true };
    public string EffectStatusText => LocalizationService.Shared.Get(
        _effectStatus is null ? "Effect.Status.Unknown" :
        _effectStatus.Missing ? "Effect.Status.Missing" :
        _effectStatus.UpdateAvailable ? "Effect.Status.Update" : "Effect.Status.Current");

    public IRelayCommand UpdateEffectCommand => _updateEffectCommand ??= new RelayCommand(
        () => RunEffectAction(node => _graph.RefreshEffectNodes(node.Id)), () => CanEditEffect && EffectHasUpdate);
    public IRelayCommand MakeEffectUniqueCommand => _makeEffectUniqueCommand ??= new RelayCommand(
        () => RunEffectAction(node => _graph.MakeEffectUnique(node.Id)), () => CanEditEffect && _node?.EffectLink?.IsExpanded == true);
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
        OnPropertyChanged(nameof(EffectHasUpdate));
        OnPropertyChanged(nameof(EffectStatusText));
        UpdateEffectCommand.NotifyCanExecuteChanged();
        MakeEffectUniqueCommand.NotifyCanExecuteChanged();
        OpenEffectCommand.NotifyCanExecuteChanged();
    }
}
