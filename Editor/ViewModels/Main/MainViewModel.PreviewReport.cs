using System.Globalization;
using CommunityToolkit.Mvvm.Input;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

/// <summary>#352: an Output Signal card in the Debug panel's list: where it is and how often it was sent.</summary>
public sealed record SentSignalRow(EffectFailurePlace Place, string Count, IRelayCommand ShowCommand)
{
    public string Name => Place.Name;
}

// What a playing effect tells of itself (docs/design/preview-report.md): #445 the node an error came from, from the editor's own
// run (the length of the effect, measured after each edit) and from the connected engines; #352 the Output Signals that the
// connected engines sent, only while the author asks for them.
public partial class MainViewModel
{
    private EffectFailure? _ownFailure;
    private IReadOnlyList<EffectValueNote> _ownValues = [];
    private EffectFailurePlace? _failurePlace;
    private string _playFailure = "";
    private IRelayCommand? _showPlayFailureCommand;
    private bool _showSentSignals;
    private IReadOnlyList<SentSignalRow> _sentSignals = [];
    private string _sentSignalsStatus = "";
    private Dictionary<Guid, ulong> _sentCounts = [];
    private readonly Dictionary<Guid, long> _sentAt = [];
    private GraphWorkspaceViewModel? _marked;
    private bool _reportWired;

    /// <summary>Why the effect stopped, and the values it plays on without (#581), one line for the editor and each engine; else empty.</summary>
    public string PlayFailure { get => _playFailure; private set => SetProperty(ref _playFailure, value); }

    public bool CanShowPlayFailure => _failurePlace is not null;
    public IRelayCommand ShowPlayFailureCommand => _showPlayFailureCommand ??= new RelayCommand(
        () => { if (_failurePlace is { } place) Show(place); }, () => _failurePlace is not null);

    /// <summary>The switch in the Debug panel. Off at every start and not saved, as <see cref="IncludePreviewDebugDraw"/>.</summary>
    public bool ShowSentSignals
    {
        get => _showSentSignals;
        set { if (SetProperty(ref _showSentSignals, value)) RefreshPreviewReport(); }
    }

    public IReadOnlyList<SentSignalRow> SentSignals { get => _sentSignals; private set => SetProperty(ref _sentSignals, value); }
    public string SentSignalsStatus { get => _sentSignalsStatus; private set => SetProperty(ref _sentSignalsStatus, value); }

    /// <summary>#151: the stages that calculated particles one by one in the editor's own run.</summary>
    internal void SetSlowStages(IReadOnlyList<SlowStage> stages) => _slowStages = stages;
    private IReadOnlyList<SlowStage> _slowStages = [];

    private void SetOwnFailure(EffectFailure? failure, IReadOnlyList<EffectValueNote> values)
    {
        _ownValues = values;
        _ownFailure = failure is { Result: 12 } ? null : failure; // #328: it plays in the game that has the node
        RefreshPreviewReport();
    }

    internal void RefreshPreviewReport()
    {
        if (!_reportWired)
        {
            _reportWired = true;
            ActiveGraphProvider.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(ActiveGraphProvider.Graph)) RefreshPreviewReport(); };
            LocalizationService.Shared.LanguageChanged += (_, _) => RefreshPreviewReport();
        }
        var peers = PreviewTelemetry.Clients();
        var failures = peers.SelectMany(peer => peer.Failures.Select(failure => (Engine: (string?)(peer.ViewerName ?? peer.Engine), Failure: failure))).ToList();
        if (_ownFailure is { } own) failures.Insert(0, (null, own));
        var values = _ownValues.Select(note => (Engine: (string?)null, Note: note)).Concat(
            peers.SelectMany(peer => peer.ValueNotes.Select(note => (Engine: (string?)(peer.ViewerName ?? peer.Engine), Note: note)))).ToList();
        var sent = ShowSentSignals ? peers.SelectMany(peer => peer.SentSignals).GroupBy(signal => signal.Node)
            .ToDictionary(group => group.Key, group => group.Max(signal => signal.Count)) : [];
        var graph = (failures.Count > 0 || values.Count > 0 || sent.Count > 0 || _slowStages.Count > 0) && ActiveDocument is { } document ? document.Workspace.CreateSnapshot() : null;

        _failurePlace = null;
        var lines = new List<string>();
        var marks = new HashSet<Guid>();
        foreach (var (engine, failure) in failures)
        {
            var place = graph is null ? null : failure.Locate(graph);
            _failurePlace ??= place;
            if (place is not null) marks.UnionWith([.. place.Path, place.NodeId]);
            var text = failure.Describe(place);
            lines.Add(engine is null ? text : engine + ": " + text);
        }
        // The editor's own run and an engine tell of the same node: once is enough.
        foreach (var same in values.GroupBy(item => (item.Note.Note, item.Note.Nodes.FirstOrDefault())))
        {
            var (engine, note) = same.First();
            var place = graph is null ? null : note.Locate(graph);
            _failurePlace ??= place;
            if (place is not null) marks.UnionWith([.. place.Path, place.NodeId]);
            var text = note.Describe(place);
            lines.Add(engine is null ? text : engine + ": " + text);
        }
        PlayFailure = string.Join(Environment.NewLine, lines);
        OnPropertyChanged(nameof(CanShowPlayFailure));
        ShowPlayFailureCommand.NotifyCanExecuteChanged();

        var rows = new List<SentSignalRow>();
        foreach (var (id, count) in sent)
            if (graph is not null && new EffectFailure(0, [id]).Locate(graph) is { } place)
                rows.Add(new(place, count.ToString("N0", CultureInfo.CurrentCulture), new RelayCommand(() => Show(place))));
        SentSignals = [.. rows.OrderBy(row => row.Name, StringComparer.CurrentCulture)];
        SentSignalsStatus = !ShowSentSignals ? "" : LocalizationService.Shared.Get(
            !peers.Any(peer => peer.Capabilities.Contains("statistics")) ? "SentSignals.NoEngine" : rows.Count == 0 ? "SentSignals.None" : "SentSignals.Since");
        // Another refresh (a connection, another document) within the second must not take the bar away; a Restart counts from 0 again.
        var now = Environment.TickCount64;
        foreach (var (id, count) in sent)
            if (count != _sentCounts.GetValueOrDefault(id)) _sentAt[id] = now;
        var grown = sent.Keys.Where(id => _sentAt.TryGetValue(id, out var at) && now - at < 900).ToHashSet();
        _sentCounts = sent;

        var workspace = ActiveGraphProvider.Graph;
        if (!ReferenceEquals(_marked, workspace)) {
            _marked?.SetPreviewReport([], new Dictionary<Guid, ulong>(), []);
            _marked?.SetStageNotes(new Dictionary<Guid, StageNote>());
        }
        _marked = workspace;
        workspace.SetPreviewReport(marks, sent, grown);
        workspace.SetStageNotes(graph is null ? new Dictionary<Guid, StageNote>() : StageNotes.Of(_slowStages, graph));
    }

    private void Show(EffectFailurePlace place) => ActiveDocument?.Workspace.NavigateToNode(place.Path, place.NodeId);
}
