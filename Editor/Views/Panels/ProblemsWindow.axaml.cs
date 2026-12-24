using System.ComponentModel;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Panels;

public partial class ProblemsWindow : UserControl
{
    private const int MostNotDrawn = 200;
    private ActiveGraphProvider? _provider;
    private GraphWorkspaceViewModel? _shown;
    private bool _notDrawnQueued;

    public ProblemsWindow()
    {
        InitializeComponent();
        DataContextChanged += (_, _) => Observe(DataContext as GraphWorkspaceViewModel);
        AttachedToVisualTree += (_, _) =>
        {
            LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
            if (_provider is null) return;
            _provider.PropertyChanged += OnActiveGraphChanged;
            DataContext = _provider.Graph;
        };
        DetachedFromVisualTree += (_, _) =>
        {
            LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
            if (_provider is not null) _provider.PropertyChanged -= OnActiveGraphChanged;
            DataContext = null;
        };
    }

    public ProblemsWindow(MainViewModel main) : this()
    {
        _provider = main.ActiveGraphProvider;
    }

    private void Observe(GraphWorkspaceViewModel? graph)
    {
        if (_shown is not null) _shown.NotDrawnRefreshed -= QueueNotDrawn;
        _shown = graph;
        if (graph is not null) graph.NotDrawnRefreshed += QueueNotDrawn;
        QueueNotDrawn();
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => QueueNotDrawn();

    // #391: the list needs the whole effect, so it is made only while this panel is there, once for all edits that wait.
    private void QueueNotDrawn()
    {
        if (_notDrawnQueued) return;
        _notDrawnQueued = true;
        Dispatcher.UIThread.Post(() =>
        {
            _notDrawnQueued = false;
            var found = _shown?.NotDrawnEverywhere() ?? [];
            NotDrawnSection.IsVisible = found.Count > 0;
            NotDrawnHeading.Text = LocalizationService.Shared.Get("NotDrawn.Section", found.Count);
            NotDrawnList.ItemsSource = found.Take(MostNotDrawn).ToArray();
            NotDrawnMore.IsVisible = found.Count > MostNotDrawn;
            NotDrawnMore.Text = LocalizationService.Shared.Get("NotDrawn.SectionMore", found.Count - MostNotDrawn);
        }, DispatcherPriority.Background);
    }

    private void OnActiveGraphChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(ActiveGraphProvider.Graph) && _provider is not null)
            DataContext = _provider.Graph;
    }
}
