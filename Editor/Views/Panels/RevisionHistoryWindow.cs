using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using LiberaFx.Extensions.Abstractions;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;

namespace LiberaFx.Views.Panels;

public sealed class RevisionHistoryWindow : UserControl
{
    private readonly MainViewModel _main;
    private readonly string? _file;
    private readonly GraphDocumentViewModel? _document;
    private readonly ComboBox _provider = new();
    private readonly ComboBox _before = new() { Width = 260 };
    private readonly ComboBox _after = new() { Width = 260 };
    private readonly TextBlock _status = new() { TextWrapping = TextWrapping.Wrap };
    private readonly GraphComparisonView _comparison = new();
    private readonly ListBox _history = new();
    private readonly ListBox _workspaceChanges = new() { MaxHeight = 170 };
    private readonly TextBlock _branch = new();
    private readonly Button _workspaceRefresh = new();
    private readonly Button _openForEdit = new();
    private readonly bool _canCompare;
    private CancellationTokenSource? _lifetime;
    private bool _busy;
    // The status and the state of the workspace are written again in a new language.
    private Func<string> _statusText = static () => "";
    private VcsWorkspaceStatus? _workspaceStatus;
    private sealed record Choice(string? Revision, string Label)
    { public override string ToString() => Label; }

    public RevisionHistoryWindow(MainViewModel main, string? resourceFile = null, bool compareGraphs = true)
    {
        _main = main;
        var active = main.ActiveDocument;
        var activeFile = Uri.TryCreate(active?.FileKey, UriKind.Absolute, out var uri) && uri.IsFile ? uri.LocalPath : null;
        _file = resourceFile ?? activeFile;
        _document = resourceFile is null || string.Equals(resourceFile, activeFile,
            OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal) ? active : null;
        _canCompare = compareGraphs;
        _provider.ItemsSource = main.Extensions.VersionControlProviders;
        _provider.DisplayMemberBinding = new Avalonia.Data.Binding("Name");
        _provider.SelectedIndex = _provider.ItemCount > 0 ? 0 : -1;
        var refresh = new IconButton
        {
            Classes = { "editor-tool" }, Icon = LiberaFx.Models.Appearance.EditorIcon.Refresh
        };
        var compare = new IconButton
        {
            Classes = { "editor-tool", "transport-primary" }, Icon = LiberaFx.Models.Appearance.EditorIcon.Check
        };
        refresh.Click += async (_, _) => await LoadHistoryAsync();
        compare.Click += async (_, _) => await CompareAsync();
        _workspaceRefresh.Click += async (_, _) => await RunWorkspaceOperationAsync(openForEdit: false);
        _openForEdit.Click += async (_, _) => await RunWorkspaceOperationAsync(openForEdit: true);
        var controls = new Border
        {
            Classes = { "editor-bar" }, BorderThickness = new Thickness(0, 0, 0, 1),
            Child = new WrapPanel
            {
                Orientation = Orientation.Horizontal, ItemSpacing = 8, LineSpacing = 4,
                Children =
                {
                    new Border
                    {
                        Classes = { "editor-toolbar-group" }, Padding = new Thickness(4, 2),
                        Child = new StackPanel
                        {
                            Orientation = Orientation.Horizontal, Spacing = 4, VerticalAlignment = VerticalAlignment.Center,
                            Children = { _provider, refresh }
                        }
                    },
                    new Border
                    {
                        Classes = { "editor-toolbar-group" }, Padding = new Thickness(4, 2),
                        Child = new StackPanel
                        {
                            Orientation = Orientation.Horizontal, Spacing = 4, VerticalAlignment = VerticalAlignment.Center,
                            Children = { _before, _after, compare }
                        }
                    }
                }
            }
        };
        _before.IsVisible = _after.IsVisible = compare.IsVisible = _canCompare;
        var workspace = new Expander
        {
            IsExpanded = resourceFile is not null,
            Margin = new Thickness(10, 0),
            Content = new StackPanel
            {
                Spacing = 6,
                Children =
                {
                    new WrapPanel { ItemSpacing = 6, Children = { _workspaceRefresh, _openForEdit } },
                    _branch, _workspaceChanges
                }
            }
        };
        var root = new Grid { RowDefinitions = new RowDefinitions("Auto,Auto,*,Auto"), RowSpacing = 6 };
        root.Children.Add(controls);
        Grid.SetRow(workspace, 1);
        root.Children.Add(workspace);
        Control results = _canCompare ? _comparison : _history;
        results.Margin = new Thickness(10, 0);
        Grid.SetRow(results, 2);
        root.Children.Add(results);
        _status.Margin = new Thickness(10, 0, 10, 8);
        _status.Classes.Add("editor-label");
        Grid.SetRow(_status, 3);
        root.Children.Add(_status);
        Content = root;
        _provider.SelectionChanged += (_, _) =>
        {
            _before.ItemsSource = null;
            _after.ItemsSource = null;
            _history.ItemsSource = null;
            ShowWorkspace(null);
            _comparison.Clear();
            Say(FileText);
            UpdateWorkspaceActions();
        };
        AttachedToVisualTree += (_, _) => _lifetime = new CancellationTokenSource();
        DetachedFromVisualTree += (_, _) =>
        {
            _lifetime?.Cancel();
            _lifetime?.Dispose();
            _lifetime = null;
        };
        _statusText = FileText;
        UpdateWorkspaceActions();
        LanguageTexts.Follow(this, () =>
        {
            var text = LocalizationService.Shared;
            Avalonia.Automation.AutomationProperties.SetName(_provider, text.Get("Vcs.Provider"));
            Name(_before, "Vcs.Before");
            Name(_after, "Vcs.After");
            Name(refresh, "Vcs.History");
            Name(compare, "Vcs.Compare");
            _workspaceRefresh.Content = text.Get("Vcs.WorkspaceRefresh");
            _openForEdit.Content = text.Get("Vcs.OpenForEdit");
            workspace.Header = text.Get("Vcs.Workspace");
            ShowWorkspace(_workspaceStatus);
            if (_after.ItemsSource is Choice[] { Length: > 0 } choices)
            {
                var selected = _after.SelectedIndex;
                _after.ItemsSource = WithWorking(choices.Skip(1));
                _after.SelectedIndex = selected;
            }
            _comparison.RefreshTexts();
            _status.Text = _statusText();
        });

        static void Name(Control control, string key)
        {
            var name = LocalizationService.Shared.Get(key);
            ToolTip.SetTip(control, name);
            Avalonia.Automation.AutomationProperties.SetName(control, name);
        }

        void UpdateWorkspaceActions()
        {
            _workspaceRefresh.IsVisible = _file is not null && _provider.SelectedItem is IVersionControlWorkspaceProvider;
            _openForEdit.IsVisible = _file is not null && _provider.SelectedItem is IVersionControlEditProvider;
            workspace.IsVisible = _workspaceRefresh.IsVisible || _openForEdit.IsVisible;
        }
    }

    private string FileText() => _file is null ? LocalizationService.Shared.Get("Vcs.SaveFirst") :
        _provider.SelectedItem is null ? LocalizationService.Shared.Get("Vcs.NoProvider") : _file;

    private void Say(Func<string> status)
    {
        _statusText = status;
        _status.Text = status();
    }

    private void Say(string key) => Say(() => LocalizationService.Shared.Get(key));

    private Choice[] WithWorking(IEnumerable<Choice> revisions) =>
        [new(null, LocalizationService.Shared.Get(_document is null ? "Vcs.WorkingFile" : "Vcs.Working")), .. revisions];

    private void ShowWorkspace(VcsWorkspaceStatus? status)
    {
        _workspaceStatus = status;
        var text = LocalizationService.Shared;
        _branch.Text = status is null ? "" : text.Get("Vcs.WorkspaceSummary", status.Branch ?? "—", status.Changes.Count);
        _workspaceChanges.ItemsSource = status?.Changes.Select(change =>
            $"{(change.PreviousRelativePath is null ? "" : change.PreviousRelativePath + " → ")}{change.RelativePath} · " +
            text.Get("Vcs.ChangeColumns", text.Get("Vcs.Change." + change.Staged), text.Get("Vcs.Change." + change.Working)))
            .ToArray();
    }

    private async Task LoadHistoryAsync()
    {
        if (_busy || _file is null || _lifetime is not { } lifetime ||
            _provider.SelectedItem is not IVersionControlProvider provider)
        {
            return;
        }
        var token = lifetime.Token;
        _busy = true;
        _provider.IsEnabled = false;
        try
        {
            var revisions = await provider.GetHistoryAsync(_file, token);
            token.ThrowIfCancellationRequested();
            if (!_main.Extensions.VersionControlProviders.Contains(provider))
                throw new InvalidOperationException("The selected provider was disabled.");
            var choices = revisions.Take(100).Select(revision =>
                new Choice(revision.Id, revision.Id[..Math.Min(8, revision.Id.Length)] + " " + revision.Summary)).ToArray();
            _before.ItemsSource = choices;
            _after.ItemsSource = _canCompare ? WithWorking(choices) : null;
            if (!_canCompare)
            {
                _history.ItemsSource = choices;
            }
            _before.SelectedIndex = choices.Length > 0 ? 0 : -1;
            _after.SelectedIndex = _canCompare ? 0 : -1;
            Say(_canCompare ? "Vcs.ReadOnly" : "Vcs.HistoryOnly");
        }
        catch (OperationCanceledException) { } // superseded by a newer request, or the view closed: nothing to report
        catch (Exception ex) { Say(() => ex.GetBaseException().Message); }
        finally { _busy = false; _provider.IsEnabled = true; }
    }

    private async Task RunWorkspaceOperationAsync(bool openForEdit)
    {
        if (_busy || _file is null || _lifetime is not { } lifetime ||
            _provider.SelectedItem is not IVersionControlProvider provider)
        {
            return;
        }
        _busy = true;
        _provider.IsEnabled = false;
        var token = lifetime.Token;
        var text = LocalizationService.Shared;
        _workspaceRefresh.IsEnabled = _openForEdit.IsEnabled = false;
        try
        {
            if (openForEdit && provider is IVersionControlEditProvider edit)
            {
                if (TopLevel.GetTopLevel(this) is not Window owner)
                {
                    return;
                }
                var cancel = new Button { Content = text.Get("Extensions.Cancel"), IsCancel = true };
                var accept = new Button { Content = text.Get("Vcs.OpenForEdit") };
                var dialog = new Window
                {
                    Title = text.Get("Vcs.OpenForEdit"), Width = 480, SizeToContent = SizeToContent.Height,
                    WindowStartupLocation = WindowStartupLocation.CenterOwner,
                    Content = new StackPanel
                    {
                        Margin = new Thickness(16), Spacing = 12,
                        Children =
                        {
                            new TextBlock { Text = text.Get("Vcs.ConfirmEdit", provider.Name, _file), TextWrapping = TextWrapping.Wrap },
                            new WrapPanel { ItemSpacing = 8, Children = { cancel, accept } }
                        }
                    }
                };
                cancel.Click += (_, _) => dialog.Close(false);
                accept.Click += (_, _) => dialog.Close(true);
                if (!await dialog.ShowDialog<bool>(owner))
                {
                    return;
                }
                token.ThrowIfCancellationRequested();
                if (!_main.Extensions.VersionControlProviders.Contains(provider) || !File.Exists(_file))
                {
                    throw new InvalidOperationException(text.Get("Vcs.EditUnavailable"));
                }
                await edit.OpenForEditAsync(_file, token);
                token.ThrowIfCancellationRequested();
                Say("Vcs.EditOpened");
            }
            if (provider is IVersionControlWorkspaceProvider workspace)
            {
                var status = await workspace.GetWorkspaceStatusAsync(_file, token);
                token.ThrowIfCancellationRequested();
                if (!_main.Extensions.VersionControlProviders.Contains(provider))
                {
                    return;
                }
                ShowWorkspace(status);
                if (!openForEdit)
                {
                    Say(FileText);
                }
            }
        }
        catch (OperationCanceledException) { } // superseded by a newer request, or the view closed: nothing to report
        catch (Exception ex) { Say(() => ex.GetBaseException().Message); }
        finally
        {
            _busy = false;
            _provider.IsEnabled = _workspaceRefresh.IsEnabled = _openForEdit.IsEnabled = true;
        }
    }

    private async Task CompareAsync()
    {
        if (_busy || !_canCompare || _file is null || _lifetime is not { } lifetime ||
            _provider.SelectedItem is not IVersionControlProvider provider ||
            _before.SelectedItem is not Choice a || _after.SelectedItem is not Choice b)
        {
            return;
        }
        var token = lifetime.Token;
        _busy = true;
        _provider.IsEnabled = false;
        try
        {
            var before = await ReadAsync(a, provider, token);
            var after = await ReadAsync(b, provider, token);
            token.ThrowIfCancellationRequested();
            if (!_main.Extensions.VersionControlProviders.Contains(provider))
                throw new InvalidOperationException("The selected provider was disabled.");
            _comparison.ShowComparison(before, after);
            Say("Vcs.Legend");
        }
        catch (OperationCanceledException) { } // superseded by a newer request, or the view closed: nothing to report
        catch (Exception ex) { Say(() => ex.GetBaseException().Message); }
        finally { _busy = false; _provider.IsEnabled = true; }
    }

    private async Task<GraphSnapshot> ReadAsync(Choice choice, IVersionControlProvider provider, CancellationToken token)
    {
        if (choice.Revision is null)
        {
            var open = _document is not null && _main.Documents.Contains(_document) ? _document :
                _main.Documents.FirstOrDefault(document => Uri.TryCreate(document.FileKey, UriKind.Absolute, out var uri) && uri.IsFile &&
                    string.Equals(uri.LocalPath, _file, OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal));
            if (open is not null)
            {
                return open.Workspace.CreateSnapshot();
            }
            using var file = File.OpenRead(_file!);
            return await GraphComparisonFile.ReadAsync(_file!, file);
        }
        var bytes = await provider.ReadRevisionAsync(_file!, choice.Revision, token);
        if (bytes.Length > 16 * 1024 * 1024)
        {
            throw new InvalidDataException("Revision exceeds 16 MiB.");
        }
        using var stream = new MemoryStream(bytes, writable: false);
        return await GraphComparisonFile.ReadAsync(_file!, stream);
    }

}
