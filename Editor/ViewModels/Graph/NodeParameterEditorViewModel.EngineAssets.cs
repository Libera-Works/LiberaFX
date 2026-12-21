using System.Collections.ObjectModel;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// #97 (docs/design/engine-resources.md): under a resource parameter, one row per target engine: the asset that
// engine has for the slot and Pick, enabled while the engine is connected (picking opens the Content window on it).
public sealed partial class NodeParameterEditorViewModel
{
    private bool _engineAssetsAttached;

    public ObservableCollection<EngineAssetRow> EngineAssets { get; } = [];
    public bool HasEngineAssets => EngineAssets.Count > 0;

    private void AttachEngineAssets()
    {
        if (_assetBrowser is null || _exposed is not null) return;
        _assetBrowser.EnginesChanged += OnEnginesChanged;
        _graph.History.StateChanged += OnEnginesChanged;
        EngineAssetPresence.Shared.Changed += OnAssetPresenceChanged;
        _engineAssetsAttached = true;
        RefreshEngineAssets();
    }

    private void DetachEngineAssets()
    {
        if (!_engineAssetsAttached || _assetBrowser is null) return;
        _assetBrowser.EnginesChanged -= OnEnginesChanged;
        _graph.History.StateChanged -= OnEnginesChanged;
        EngineAssetPresence.Shared.Changed -= OnAssetPresenceChanged;
        _engineAssetsAttached = false;
    }

    private void OnEnginesChanged(object? sender, EventArgs e)
    {
        if (!_disposed) RefreshEngineAssets();
    }

    private void RefreshEngineAssets()
    {
        NotifyMissingAsset();
        if (!_engineAssetsAttached || _assetBrowser is null) return;
        var target = IsResourceParameter ? ResourceAssignment.TargetForParameter(_node, Id) : null;
        var location = target is null ? null : ResourceAssignment.Location(target);
        var rows = new List<EngineAssetRow>();
        if (location is not null)
        {
            var connected = _assetBrowser.ConnectedEngines();
            var assigned = EngineResourceBindings.For(_graph.ResourceIdentities, _node.Id, _graph.CurrentGraphPath, location);
            foreach (var id in _graph.TargetEngines)
            {
                var engine = EngineTargets.Find(id);
                if (engine is null) continue;
                var connection = connected.FirstOrDefault(item => item.Engine == id);
                var value = assigned.FirstOrDefault(item => item.Engine == id && connection?.ReadyProject == item.Project)
                    ?? assigned.FirstOrDefault(item => item.Engine == id);
                rows.Add(new EngineAssetRow(engine.DisplayName, value?.Value, connection?.ClientId,
                    connection is not null && CanEditValue, this));
            }
        }
        if (rows.Count == EngineAssets.Count && rows.Zip(EngineAssets).All(pair => pair.First.SameAs(pair.Second))) return;
        EngineAssets.Clear();
        foreach (var row in rows) EngineAssets.Add(row);
        OnPropertyChanged(nameof(HasEngineAssets));
    }

    internal void PickFromEngine(Guid clientId)
    {
        if (_assetBrowser is null || !CanEditValue) return;
        _assetBrowser.SelectPeer(clientId);
        OpenResourceBrowser();
    }
}

public sealed class EngineAssetRow : ObservableObject
{
    private readonly NodeParameterEditorViewModel _owner;

    internal EngineAssetRow(string engine, string? value, Guid? clientId, bool canPick, NodeParameterEditorViewModel owner)
    {
        Engine = engine;
        Value = value;
        ClientId = clientId;
        CanPick = canPick;
        _owner = owner;
        PickCommand = new RelayCommand(() => { if (ClientId is { } id) _owner.PickFromEngine(id); }, () => CanPick);
    }

    public string Engine { get; }
    public string? Value { get; }
    public Guid? ClientId { get; }
    public bool CanPick { get; }
    public bool IsConnected => ClientId is not null;
    public string ValueText => Value ?? LocalizationService.Shared.Get("Resources.EngineAssetNotSet");
    public string StateText => LocalizationService.Shared.Get(IsConnected ? "Resources.EngineConnected" : "Resources.EngineNotConnected");
    public string PickHint => LocalizationService.Shared.Get(IsConnected ? "Resources.EnginePickHint" : "Resources.EnginePickOffline", Engine);
    public IRelayCommand PickCommand { get; }

    internal bool SameAs(EngineAssetRow other) => Engine == other.Engine && Value == other.Value &&
        ClientId == other.ClientId && CanPick == other.CanPick;
}
