using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using LiberaFx.Services.EnginePlugins;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Windows;

/// <summary>#365: installs the plugin into a project of an engine, or updates it. It shows what it will write, and asks before it replaces a file that the user may have changed.</summary>
public sealed class InstallPluginWindow : Window
{
    private readonly LocalizationService _text = LocalizationService.Shared;
    private readonly string? _checkout;
    private readonly string _program, _version;
    private readonly CancellationTokenSource _closed = new();
    private readonly ComboBox _projects = new() { Name = "PluginProject", HorizontalAlignment = HorizontalAlignment.Stretch };
    private readonly SelectableTextBlock _engine = Said("PluginEngine"), _place = Said("PluginPlace"), _there = Said("PluginThere"), _comes = Said("PluginComes");
    private readonly TextBlock _summary = new() { Name = "PluginSummary", TextWrapping = TextWrapping.Wrap };
    private readonly ListBox _changes = new() { Name = "PluginChanges", MaxHeight = 220 };
    private readonly CheckBox _replace = new() { Name = "PluginReplaceYours" };
    private readonly ProgressBar _progress = new() { Name = "PluginProgress", Minimum = 0, Maximum = 1, IsVisible = false };
    private readonly TextBlock _message = new() { Name = "PluginMessage", TextWrapping = TextWrapping.Wrap };
    private readonly Button _choose, _again, _file, _install;
    private EngineProject? _project;
    private PluginFiles? _files;
    private PluginPlan? _plan;
    private bool _busy, _filling;

    public InstallPluginWindow() : this(PluginFiles.CheckoutOf(AppContext.BaseDirectory), AppContext.BaseDirectory, AppUpdateService.GetCurrentVersion()) { }

    /// <param name="checkout">The sources that the editor was built from; null for an editor of a release.</param>
    internal InstallPluginWindow(string? checkout, string program, string version)
    {
        (_checkout, _program, _version) = (checkout, program, version);
        Title = _text.Get("EnginePlugin.Title");
        Width = 680;
        this.Bind(BackgroundProperty, this.GetResourceObservable("EffectWindowBackgroundBrush"));
        SizeToContent = SizeToContent.Height;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        Button Action(string name, string key, Func<Task> run)
        {
            var button = new Button { Name = name, Content = _text.Get("EnginePlugin." + key) };
            button.Classes.Add("editor-action");
            button.Click += async (_, _) => await run();
            return button;
        }
        _choose = Action("PluginChoose", "Choose", ChooseProjectAsync);
        _again = Action("PluginAgain", "Again", () => LookAsync());
        _file = Action("PluginFile", "UseFile", ChooseFileAsync);
        _install = Action("PluginInstall", "Install", InstallAsync);
        var close = Action("PluginClose", "Close", () => { Close(); return Task.CompletedTask; });
        close.IsCancel = true;
        ToolTip.SetTip(_file, _text.Get("EnginePlugin.UseFileHelp"));
        _replace.IsCheckedChanged += (_, _) => Buttons();
        _projects.SelectionChanged += async (_, _) => { if (!_filling && _projects.SelectedItem is string folder) await OpenAsync(folder); };
        Fill(RecentEngineProjects.Load(), null);

        var facts = new Grid { ColumnDefinitions = new("Auto,*"), RowSpacing = 6, ColumnSpacing = 12 };
        foreach (var (key, value) in new[] { ("Engine", _engine), ("Place", _place), ("There", _there), ("Comes", _comes) })
        {
            var label = new TextBlock { Text = _text.Get("EnginePlugin." + key) };
            label.Classes.Add("editor-label");
            Grid.SetRow(label, facts.RowDefinitions.Count);
            Grid.SetRow(value, facts.RowDefinitions.Count);
            Grid.SetColumn(value, 1);
            facts.RowDefinitions.Add(new(GridLength.Auto));
            facts.Children.Add(label);
            facts.Children.Add(value);
        }
        var project = new Grid { ColumnDefinitions = new("*,Auto,Auto"), ColumnSpacing = 8, Children = { _projects, _choose, _again } };
        Grid.SetColumn(_choose, 1);
        Grid.SetColumn(_again, 2);
        Content = new StackPanel
        {
            Margin = new Avalonia.Thickness(20), Spacing = 12,
            Children =
            {
                new TextBlock { Text = _text.Get("EnginePlugin.Purpose"), TextWrapping = TextWrapping.Wrap }, project, facts, _summary, _changes, _replace, _progress, _message,
                new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right, Spacing = 8, Children = { _file, close, _install } }
            }
        };
        Closed += (_, _) => { _closed.Cancel(); if (!_busy) _files?.Dispose(); };
        Tell(null);
    }

    private static SelectableTextBlock Said(string name) => new() { Name = name, TextWrapping = TextWrapping.Wrap };

    private bool Links => _checkout is not null && _project?.Engine == PluginEngine.Unreal;

    /// <summary>Another project was chosen.</summary>
    internal Task OpenAsync(string folder)
    {
        Forget();
        return DoAsync(async () =>
        {
            _project = await Task.Run(() => EngineProject.In(folder));
            Fill(_projects.Items.OfType<string>().Where(other => other != _project.Folder).Prepend(_project.Folder), _project.Folder);
            await PlanAsync();
        });
    }

    private Task LookAsync() => _project is null ? Task.CompletedTask : DoAsync(PlanAsync);

    private async Task PlanAsync()
    {
        var project = _project!;
        _plan = await Task.Run(() =>
        {
            if (_checkout is not null && !Links)
            {
                _files?.Dispose();
                _files = null; // the sources may be others now
                _files = PluginFiles.FromCheckout(_checkout, project.Engine, _program);
            }
            return Links ? PluginInstall.Look(project) : PluginInstall.Plan(project, _files);
        });
    }

    private async Task ChooseProjectAsync()
    {
        try
        {
            var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions { Title = _text.Get("EnginePlugin.Choose"), AllowMultiple = false });
            if (folders.Count == 1 && folders[0].TryGetLocalPath() is { } path) await OpenAsync(path);
        }
        catch (Exception error) { Tell(HandlerFailure.Report(this, error, "Engine plugin")); }
    }

    private async Task ChooseFileAsync()
    {
        try
        {
            var files = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions { Title = _text.Get("EnginePlugin.UseFile"), AllowMultiple = false, FileTypeFilter = [new("ZIP") { Patterns = ["*.zip"] }] });
            if (files.Count == 1 && files[0].TryGetLocalPath() is { } path) await UseFileAsync(path);
        }
        catch (Exception error) { Tell(HandlerFailure.Report(this, error, "Engine plugin")); }
    }

    internal Task UseFileAsync(string path) => UseAsync(() => Task.Run(() => PluginFiles.FromZip(new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read), path, _project!)));

    private Task UseAsync(Func<Task<PluginFiles>> get) => DoAsync(async () =>
    {
        var files = await get();
        _files?.Dispose();
        _files = files;
        await PlanAsync();
    });

    /// <summary>The one button: it gets the plugin when it is not here yet, and installs it when what it will write is on the screen.</summary>
    private Task InstallAsync()
    {
        if (_project is not { } project || _plan is not { } plan) return Task.CompletedTask;
        if (!Links && _files is null) return UseAsync(() => PluginDownload.RunAsync(project, _version, new Progress<double>(value => _progress.Value = value), _closed.Token));
        return DoAsync(async () =>
        {
            var (files, replace) = (_files, _replace.IsChecked == true);
            var backup = await Task.Run(() => Links ? PluginInstall.LinkTo(project, _checkout!) : PluginInstall.Install(project, files!, plan, replace));
            RecentEngineProjects.Add(project.Folder);
            _replace.IsChecked = false;
            await PlanAsync();
            var compiles = Links || project.Engine == PluginEngine.Unreal && files!.EngineVersion.Length == 0;
            return _text.Get($"EnginePlugin.Done.{project.Engine}{(compiles ? "Source" : "")}") + (backup is null ? "" : "\n" + _text.Get("EnginePlugin.Backup", backup));
        });
    }

    private Task DoAsync(Func<Task> run) => DoAsync(async () => { await run(); return null; });

    private async Task DoAsync(Func<Task<string?>> run)
    {
        if (_busy) return;
        _busy = true;
        _progress.Value = 0;
        _progress.IsVisible = true;
        _message.Text = "";
        Buttons();
        string? problem = null, done = null;
        try { done = await run(); }
        catch (OperationCanceledException) when (_closed.IsCancellationRequested) { }
        catch (PluginProblem error) { problem = error.Message; }
        catch (HttpRequestException error) { problem = _text.Get("EnginePlugin.NoDownload", error.Message, AppUpdateReleases); }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { problem = _text.Get("EnginePlugin.Stopped", error.Message); }
        catch (Exception error) { problem = HandlerFailure.Report(this, error, "Engine plugin"); }
        _busy = false;
        if (_closed.IsCancellationRequested) { _files?.Dispose(); return; }
        Tell(problem, done);
    }

    private const string AppUpdateReleases = "https://github.com/Libera-Works/LiberaFX/releases";

    private void Forget()
    {
        if (_busy) return;
        _files?.Dispose();
        (_project, _files, _plan) = (null, null, null);
        _replace.IsChecked = false;
    }

    private void Fill(IEnumerable<string> folders, string? selected)
    {
        _filling = true;
        string[] shown = [.. folders];
        _projects.ItemsSource = shown;
        _projects.SelectedItem = selected;
        _filling = false;
    }

    private void Tell(string? problem, string? done = null)
    {
        _progress.IsVisible = false;
        var (project, plan) = (_project, _plan);
        string Version(string version) => version.Length > 0 ? version : _text.Get("EnginePlugin.NoVersion");
        _engine.Text = project is null ? "" : $"{project.Engine} {project.EngineVersion}".TrimEnd();
        _place.Text = project?.Target ?? "";
        _there.Text = plan is null ? "" : plan.Link is { } link ? _text.Get("EnginePlugin.LinkedTo", link) : plan.Installed ? Version(plan.Version) : _text.Get("EnginePlugin.Nothing");
        _comes.Text = project is null ? "" : _checkout is not null ? _text.Get(Links ? "EnginePlugin.FromLink" : "EnginePlugin.FromCheckout", _checkout)
            : _files is not null ? Version(_files.Version) : AppUpdateService.IsDevelopmentBuild(_version) ? _text.Get("EnginePlugin.OnlyFile") : _text.Get("EnginePlugin.FromRelease", _version);
        var yours = plan?.Yours ?? [];
        var open = project?.IsOpen() == true;
        _summary.Text = project is null || plan is null ? "" : open ? _text.Get("EnginePlugin.IsOpen", project.Name, project.Engine)
            : plan.Link is not null ? (IsLinked ? _text.Get("EnginePlugin.UpToDate") : _text.Get("EnginePlugin.IsLink", project.Target, plan.Link))
            : Links ? _text.Get(plan.Installed ? "EnginePlugin.LinkMoves" : "EnginePlugin.LinkNew", project.Folder)
            : _files is null ? (yours.Count > 0 ? _text.Get("EnginePlugin.YouChanged", yours.Count) : "")
            : plan.IsUpToDate ? _text.Get("EnginePlugin.UpToDate") : _text.Get("EnginePlugin.WillWrite", plan.New.Count, plan.Replaced.Count, plan.Removed.Count);
        _summary.IsVisible = _summary.Text.Length > 0;
        string[] lines = plan is null || plan.Link is not null ? [] : [.. yours.Select(name => _text.Get("EnginePlugin.Yours", name)), .. plan.Replaced.Select(name => "~ " + name), .. plan.Removed.Select(name => "− " + name), .. plan.New.Select(name => "+ " + name)];
        _changes.ItemsSource = lines;
        _changes.IsVisible = lines.Length > 0;
        _replace.Content = new TextBlock { Text = _text.Get("EnginePlugin.ReplaceYours", yours.Count), TextWrapping = TextWrapping.Wrap };
        _replace.IsVisible = _files is not null && yours.Count > 0;
        _install.Content = _text.Get("EnginePlugin." + (Links ? "Link" : _files is null && _checkout is null ? "Download" : plan?.Installed == true ? "Update" : "Install"));
        _message.Text = problem ?? done ?? "";
        _message.IsVisible = _message.Text.Length > 0;
        if (problem is null) _message.ClearValue(TextBlock.ForegroundProperty);
        else _message.Bind(TextBlock.ForegroundProperty, this.GetResourceObservable("EffectErrorBrush"));
        Buttons(open);
    }

    private bool IsLinked => _checkout is not null && _project is { } project && _plan?.Link is { } link && PluginInstall.IsLinkTo(link, _checkout, project);

    private void Buttons(bool? open = null)
    {
        _projects.IsEnabled = _choose.IsEnabled = !_busy;
        _again.IsEnabled = !_busy && _project is not null;
        _file.IsVisible = _checkout is null;
        _file.IsEnabled = !_busy && _plan is { Link: null };
        _install.IsEnabled = !_busy && _project is { } project && _plan is { Link: null } plan && (open ?? project.IsOpen()) == false &&
            (Links || (_files is null ? _checkout is null && !AppUpdateService.IsDevelopmentBuild(_version) : !plan.IsUpToDate && (plan.Yours.Count == 0 || _replace.IsChecked == true)));
    }
}
