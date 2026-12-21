using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Markup.Xaml.MarkupExtensions;
using Avalonia.Media;
using Avalonia.Threading;
using LiberaFx.Models.Dependencies;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

/// <summary>
/// #203: the active effect's dependencies, in plain text: what it depends on, what depends on it, and the project
/// checks. Kept minimal on purpose (the UI phase designs the real view); it follows the project graph as it changes.
/// </summary>
public sealed class DependenciesWindow : Window
{
    private readonly MainViewModel _main;
    private readonly StackPanel _body = new() { Spacing = 4, Margin = new Thickness(12) };

    public DependenciesWindow(MainViewModel main)
    {
        _main = main;
        Width = 720;
        Height = 520;
        MinWidth = 360;
        MinHeight = 200;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        var refresh = new Button { Margin = new Thickness(12, 12, 12, 0), HorizontalAlignment = HorizontalAlignment.Left };
        refresh.Click += async (_, _) => await _main.RefreshDependenciesAsync();
        var layout = new DockPanel();
        DockPanel.SetDock(refresh, Avalonia.Controls.Dock.Top);
        layout.Children.Add(refresh);
        layout.Children.Add(new ScrollViewer { Content = _body });
        Content = layout;
        void Words()
        {
            Title = LocalizationService.Shared.Get("Dependencies.Title");
            refresh.Content = LocalizationService.Shared.Get("Dependencies.Refresh");
            Render();
        }
        void OnChanged(object? sender, EventArgs e) => Dispatcher.UIThread.Post(Render);
        void OnLanguage(object? sender, EventArgs e) => Words();
        Opened += (_, _) =>
        {
            ProjectDependencyService.Shared.Changed += OnChanged;
            LocalizationService.Shared.LanguageChanged += OnLanguage;
            _ = _main.RefreshDependenciesAsync();
        };
        Closed += (_, _) =>
        {
            ProjectDependencyService.Shared.Changed -= OnChanged;
            LocalizationService.Shared.LanguageChanged -= OnLanguage;
        };
        Words();
    }

    private void Render()
    {
        var text = LocalizationService.Shared;
        var service = ProjectDependencyService.Shared;
        var graph = service.Graph;
        _body.Children.Clear();
        Line(service.Roots.Count == 0 ? text.Get("Dependencies.ScopeNone")
            : text.Get("Dependencies.Scope", string.Join("; ", service.Roots)));
        if (graph.Incomplete)
            Line(text.Get("Dependencies.Incomplete", graph.Unread.Count, string.Join("; ", graph.Unread.Take(5))), warning: true);
        if (_main.ActiveDocument is not { } document) { Line(text.Get("Dependencies.NoDocument")); return; }
        var workspace = document.Workspace;
        var key = EffectDependencies.EffectVertex(workspace.AssetId, workspace.ProjectFilePath,
            Path.GetFileNameWithoutExtension(document.FileName)).Key;
        Heading(text.Get("Dependencies.DependsOn"));
        Rows(DependencyQueries.DependsOn(graph, key));
        Heading(text.Get("Dependencies.DependedBy"));
        Rows(DependencyQueries.DependedBy(graph, key));
        Heading(text.Get("Dependencies.Problems"));
        var issues = service.Issues.Where(issue => issue.Edge.From == key).ToArray();
        if (issues.Length == 0) Line(text.Get("Dependencies.None"));
        foreach (var issue in issues) Line(DependencyText.Describe(issue), issue.Severity == DependencyIssueSeverity.Warning);
    }

    private void Rows(IReadOnlyList<DependencyRow> rows)
    {
        if (rows.Count == 0) { Line(LocalizationService.Shared.Get("Dependencies.None")); return; }
        foreach (var row in rows)
            Line(LocalizationService.Shared.Get("Dependencies.Row", DependencyText.Kind(row.Edge), DependencyText.Vertex(row.Other),
                row.Through.Count == 0 ? row.Edge.NodeName : string.Join(", ", row.Through.Select(vertex => vertex.Name))));
    }

    private void Heading(string value) =>
        _body.Children.Add(new TextBlock { Text = value, FontWeight = FontWeight.SemiBold, Margin = new Thickness(0, 8, 0, 0) });

    private void Line(string value, bool warning = false)
    {
        var line = new TextBlock { Text = value, TextWrapping = TextWrapping.Wrap };
        if (warning) line.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectErrorBrush"));
        _body.Children.Add(line);
    }
}
