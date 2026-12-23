using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.Globals;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Global Game I/O (#290, docs/design/global-game-io.md §2): the inputs and outputs all effects share. A
// field is saved when it is left; the file is read again before each save.
public partial class SettingsWindow
{
    private readonly Dictionary<Guid, TextBlock> _globalUses = [];
    private static string G(string key, params object[] values) => LocalizationService.Shared.Get("GlobalGameIo." + key, values);

    private void InitializeGlobalGameIo()
    {
        // How many effects use an entry comes from the dependency scan, which runs again when the page is shown.
        void Counted(object? sender, EventArgs e) => Dispatcher.UIThread.Post(ShowGlobalUses);
        GlobalGameIoRows.AttachedToVisualTree += (_, _) =>
        {
            ProjectDependencyService.Shared.Changed += Counted;
            if (DataContext is MainViewModel model) _ = model.RefreshDependenciesAsync();
        };
        GlobalGameIoRows.DetachedFromVisualTree += (_, _) => ProjectDependencyService.Shared.Changed -= Counted;
        GlobalGameIoKind.SelectionChanged += (_, _) => FillGlobalTypes(GlobalGameIoType, GlobalGameIo.Kinds[Math.Max(0, GlobalGameIoKind.SelectedIndex)], null);
    }

    private void LoadGlobalGameIo(TeamProfile profile)
    {
        GlobalGameIoProject.Text = G("Settings.Project", profile.Name);
        var kind = Math.Max(0, GlobalGameIoKind.SelectedIndex);
        GlobalGameIoKind.ItemsSource = GlobalGameIo.Kinds.Select(KindText).ToArray();
        GlobalGameIoKind.SelectedIndex = kind;
        FillGlobalTypes(GlobalGameIoType, GlobalGameIo.Kinds[kind], null);
        _globalUses.Clear();
        GlobalGameIoRows.Children.Clear();
        var list = profile.Settings.EffectiveGlobalGameIo;
        if (list.Count == 0) GlobalGameIoRows.Children.Add(new TextBlock { Text = G("Settings.Empty"), Classes = { "editor-label" } });
        foreach (var group in list.GroupBy(entry => entry.Kind).OrderBy(group => GlobalGameIo.Kinds.ToList().IndexOf(group.Key)))
        {
            GlobalGameIoRows.Children.Add(new TextBlock { Text = KindText(group.Key), Classes = { "editor-label" } });
            foreach (var entry in group.OrderBy(entry => entry.Name, StringComparer.OrdinalIgnoreCase)) GlobalGameIoRows.Children.Add(GlobalRow(entry));
        }
        ShowGlobalUses();
        GlobalGameIoFolders.Children.Clear();
        foreach (var plugin in GlobalGameIoFiles.Plugins)
        {
            var folder = Field(plugin == "c" ? "C" : char.ToUpperInvariant(plugin[0]) + plugin[1..], profile.Settings.GlobalGameIoFiles?.FirstOrDefault(output => output.Plugin == plugin)?.Folder ?? "", 420,
                (settings, text) => settings with
                {
                    GlobalGameIoFiles = [.. (settings.GlobalGameIoFiles ?? []).Where(output => output.Plugin != plugin).Concat(text.Length == 0 ? [] : [new GlobalGameIoOutput(plugin, text)])
                        .OrderBy(output => GlobalGameIoFiles.Plugins.ToList().IndexOf(output.Plugin))]
                });
            folder.PlaceholderText = null; // the label is beside it
            var row = new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 8 };
            row.Children.Add(new TextBlock { Text = AutomationProperties.GetName(folder), Width = 70, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center, Classes = { "editor-label" } });
            row.Children.Add(folder);
            GlobalGameIoFolders.Children.Add(row);
        }
    }

    private static string KindText(string kind) => G("Kind." + kind);

    private WrapPanel GlobalRow(GlobalGameIoEntry entry)
    {
        ProjectSettings Changed(ProjectSettings settings, Func<GlobalGameIoEntry, GlobalGameIoEntry> change) => settings with
        {
            GlobalGameIo = settings.EffectiveGlobalGameIo.Select(item => (entry.Id == Guid.Empty ? item.Id == Guid.Empty && item.Name == entry.Name && item.Kind == entry.Kind : item.Id == entry.Id) ? change(item) : item).ToArray()
        };
        var name = LocalizationService.Shared.Get("Editor.Parameter.Name");
        var row = new WrapPanel { Tag = entry };
        row.Children.Add(Field(name, entry.Name, 180, (settings, text) => Changed(settings, item => item with { Name = text })));
        var type = new ComboBox { Width = 135 };
        AutomationProperties.SetName(type, LocalizationService.Shared.Get("Editor.Parameter.Type") + " " + entry.Name);
        FillGlobalTypes(type, entry.Kind, entry.Type);
        type.SelectionChanged += (_, _) =>
        {
            var chosen = GlobalTypes(entry.Kind).ElementAtOrDefault(type.SelectedIndex);
            if (type.SelectedIndex < 0 || chosen == entry.Type) return;
            // The initial value of another type means nothing here.
            SaveGlobals(settings => Changed(settings, item => item with { Type = chosen, Initial = null }));
        };
        row.Children.Add(type);
        if (!entry.IsSignal)
            row.Children.Add(Field(G("Settings.Initial"), GlobalGameIo.InitialText(entry), entry.TypeIndex == GlobalGameIo.MatrixType ? 300 : 120, (settings, text) => Changed(settings, item =>
                item with { Initial = item.TypeIndex is { } index ? GlobalGameIo.ParseInitial(index, text) : null })));
        row.Children.Add(Field(G("Settings.Note"), entry.Note ?? "", 200, (settings, text) => Changed(settings, item => item with { Note = text.Length == 0 ? null : text })));
        var uses = new TextBlock { VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center, Classes = { "editor-label" } };
        if (entry.Id != Guid.Empty) _globalUses[entry.Id] = uses;
        row.Children.Add(uses);
        var delete = new Button { Content = G("Settings.Delete") };
        AutomationProperties.SetName(delete, G("Settings.Delete") + " " + entry.Name);
        var asked = false;
        delete.Click += (_, _) =>
        {
            // Game code may use an entry that no effect does, so the first click only asks.
            if (!asked) { asked = true; delete.Content = G("Settings.DeleteSure"); return; }
            SaveGlobals(settings => settings with { GlobalGameIo = settings.EffectiveGlobalGameIo.Where(item => entry.Id == Guid.Empty ? item.Name != entry.Name || item.Kind != entry.Kind : item.Id != entry.Id).ToArray() });
        };
        row.Children.Add(delete);
        foreach (var part in row.Children) part.Margin = new Thickness(0, 0, 8, 4);
        return row;
    }

    // A text field that saves when it is left or with Enter.
    private TextBox Field(string label, string value, double width, Func<ProjectSettings, string, ProjectSettings> save) =>
        CommitBox(label, value, width, text => SaveGlobals(settings => save(settings, text)));

    private static TextBox CommitBox(string label, string value, double width, Func<string, bool> save)
    {
        var box = new TextBox { Text = value, Width = width, PlaceholderText = label };
        AutomationProperties.SetName(box, label);
        ToolTip.SetTip(box, label);
        void Commit()
        {
            var text = box.Text?.Trim() ?? "";
            if (text == value) return;
            var previous = value;
            value = text; // the rows are built again on success; a refused text stays to be corrected
            if (!save(text)) value = previous;
        }
        box.LostFocus += (_, _) => Commit();
        box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { e.Handled = true; Commit(); } };
        return box;
    }

    private static IReadOnlyList<string?> GlobalTypes(string kind) =>
        kind == GlobalGameIo.InputProperty ? [.. GlobalGameIo.TypeNames] : [null, .. GlobalGameIo.TypeNames.Where(type => type != "Bool")];

    private static void FillGlobalTypes(ComboBox box, string kind, string? selected)
    {
        var types = GlobalTypes(kind);
        box.ItemsSource = types.Select(type => type is null ? G("NoValue") : LocalizationService.Shared.Get("Editor.Option.Property" + type)).ToArray();
        box.SelectedIndex = Math.Max(0, types.ToList().IndexOf(selected));
    }

    private void ShowGlobalUses()
    {
        var graph = ProjectDependencyService.Shared.Graph;
        foreach (var (id, text) in _globalUses)
        {
            var effects = graph.DependedBy(DependencyKeys.Library(DependencyKeys.Global, id)).Select(edge => edge.From).Distinct().Select(key => graph.Find(key)?.Name ?? key).Order().ToArray();
            text.Text = G(graph.Incomplete ? "Settings.UsesAtLeast" : "Settings.Uses", effects.Length);
            ToolTip.SetTip(text, effects.Length == 0 ? G("Settings.UsesTip") : string.Join("\n", effects));
        }
    }

    private void OnAddGlobalGameIoClick(object? sender, RoutedEventArgs e)
    {
        var kind = GlobalGameIo.Kinds[Math.Max(0, GlobalGameIoKind.SelectedIndex)];
        var type = GlobalTypes(kind)[Math.Max(0, GlobalGameIoType.SelectedIndex)];
        var name = GlobalGameIoName.Text?.Trim() ?? "";
        if (SaveGlobals(settings => settings with { GlobalGameIo = [.. settings.EffectiveGlobalGameIo, new GlobalGameIoEntry(Guid.NewGuid(), name, kind, type)] })) GlobalGameIoName.Text = "";
    }

    private bool SaveGlobals(Func<ProjectSettings, ProjectSettings> change)
    {
        if (DataContext is not MainViewModel model) return false;
        var profiles = model.TeamProfiles;
        var saved = profiles.SaveGlobalGameIo(profiles.Active.Id, change);
        GlobalGameIoError.Text = saved ? "" : profiles.Status;
        // Not inside the event of a control that goes away with the old rows.
        if (saved) Dispatcher.UIThread.Post(() => { if (DataContext is MainViewModel now) LoadGlobalGameIo(now.TeamProfiles.Active); });
        return saved;
    }
}
