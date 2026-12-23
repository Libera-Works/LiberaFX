using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Dependencies;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Shared Names (#218, #367, docs/design/shared-point-sets.md §3.1): the project's shared Point Set names and
// groups. A field is saved when it is left; the file is read again before each save. MCP works on the same list.
public partial class SettingsWindow
{
    private readonly List<(SharedPointName Entry, TextBlock Text)> _sharedNameUses = [];
    private List<Guid> _newSharedNameMembers = [];
    private static string Shared(string key, params object[] values) => LocalizationService.Shared.Get("PointSet.SharedNames." + key, values);

    private void InitializeSharedNames()
    {
        // How many effects read a name comes from the dependency scan, which runs again when the page is shown.
        void Counted(object? sender, EventArgs e) => Dispatcher.UIThread.Post(ShowSharedNameUses);
        SharedNameRows.AttachedToVisualTree += (_, _) =>
        {
            ProjectDependencyService.Shared.Changed += Counted;
            if (DataContext is MainViewModel model) _ = model.RefreshDependenciesAsync();
        };
        SharedNameRows.DetachedFromVisualTree += (_, _) => ProjectDependencyService.Shared.Changed -= Counted;
    }

    private void LoadSharedNames(TeamProfile profile)
    {
        SharedNamesProject.Text = Shared("Project", profile.Name);
        SharedNameRows.Children.Clear();
        _sharedNameUses.Clear();
        var names = profile.EffectiveSharedPointNames;
        SharedNamesNone.IsVisible = names.Count == 0;
        foreach (var entry in names.OrderBy(entry => entry.Name, StringComparer.CurrentCultureIgnoreCase)) SharedNameRows.Children.Add(SharedNameRow(names, entry));
        ShowSharedNameUses();
        _newSharedNameMembers = [];
        SharedNameAttributes.IsEnabled = true;
        SharedNameMembers.IsVisible = names.Any(entry => !entry.IsGroup);
        SharedNameMembersHost.Child = MemberButton(names, [], Shared("Members"), picked =>
        {
            _newSharedNameMembers = [.. picked];
            SharedNameAttributes.IsEnabled = picked.Count == 0; // a group has the attributes of its names
        }, closed: null);
    }

    private WrapPanel SharedNameRow(IReadOnlyList<SharedPointName> names, SharedPointName entry)
    {
        var row = new WrapPanel { Tag = entry };
        row.Children.Add(CommitBox(Shared("NameField"), entry.Name, 260, text => SaveSharedNames(list => SharedPointNames.With(list, Present(list, entry.Id) with { Name = text }))));
        var attributes = CommitBox(Shared("AttributesField"), SharedPointNames.AttributeText(entry.Attributes), 300,
            text => SaveSharedNames(list => SharedPointNames.WithAttributes(list, entry.Id, SharedPointNames.ParseAttributes(text))));
        if (SharedPointNames.GroupsOf(names, entry.Id) is [var group, ..])
        {
            attributes.IsReadOnly = true;
            ToolTip.SetTip(attributes, Shared("SetByGroup", group.Name));
        }
        else if (entry.IsGroup) ToolTip.SetTip(attributes, Shared("SetsNames"));
        row.Children.Add(attributes);
        if (entry.IsGroup)
            row.Children.Add(MemberButton(names, entry.Members!, Shared("Members") + " " + entry.Name, picked: null,
                members => SaveSharedNames(list => SharedPointNames.WithMembers(list, entry.Id, members))));
        var uses = new TextBlock { VerticalAlignment = VerticalAlignment.Center, Classes = { "editor-label" } };
        _sharedNameUses.Add((entry, uses));
        row.Children.Add(uses);
        var delete = new Button { Content = Shared("Delete") };
        AutomationProperties.SetName(delete, Shared("Delete") + " " + entry.Name);
        var asked = false;
        delete.Click += (_, _) =>
        {
            // The game may publish a name that no effect reads, so the first click only asks.
            if (!asked && SharedPointNames.GroupsOf(names, entry.Id).Count == 0)
            {
                asked = true;
                var readers = SharedPointReaders.Effects(entry, names, ProjectDependencyService.Shared.Graph).Count;
                delete.Content = readers == 0 ? Shared("DeleteSure") : Shared("DeleteRead", readers);
                return;
            }
            SaveSharedNames(list => SharedPointNames.Without(list, entry.Id));
        };
        row.Children.Add(delete);
        foreach (var part in row.Children) part.Margin = new Thickness(0, 0, 8, 4);
        return row;
    }

    private static SharedPointName Present(IReadOnlyList<SharedPointName> list, Guid id) =>
        list.FirstOrDefault(item => item.Id == id) ?? throw new InvalidDataException(Shared("Gone"));

    // The names of a group, as boxes in a drop-down. Only names with the same attributes go together.
    private static Button MemberButton(IReadOnlyList<SharedPointName> names, IReadOnlyList<Guid> members, string label,
        Action<IReadOnlyList<Guid>>? picked, Func<IReadOnlyList<Guid>, bool>? closed)
    {
        var chosen = members.ToList();
        var button = new Button { VerticalAlignment = VerticalAlignment.Center };
        AutomationProperties.SetName(button, label);
        var boxes = names.Where(entry => !entry.IsGroup).OrderBy(entry => entry.Name, StringComparer.CurrentCultureIgnoreCase)
            .Select(entry => new CheckBox { Content = new TextBlock { Text = entry.Name }, Tag = entry, IsChecked = chosen.Contains(entry.Id) }).ToArray();
        void Show()
        {
            button.Content = chosen.Count == 0 ? Shared("ChooseMembers") : Shared("MemberCount", chosen.Count);
            var first = chosen.Count == 0 ? null : names.FirstOrDefault(entry => entry.Id == chosen[0]);
            foreach (var box in boxes)
            {
                box.IsEnabled = first is null || box.IsChecked == true || SharedPointNames.SameSchema(first, (SharedPointName)box.Tag!);
                ToolTip.SetTip(box, box.IsEnabled ? null : Shared("OtherAttributes"));
                ToolTip.SetShowOnDisabled(box, true);
            }
            ToolTip.SetTip(button, chosen.Count == 0 ? null : string.Join("\n", chosen.Select(id => names.FirstOrDefault(entry => entry.Id == id)?.Name)));
        }
        foreach (var box in boxes)
            box.IsCheckedChanged += (_, _) =>
            {
                var id = ((SharedPointName)box.Tag!).Id;
                chosen.Remove(id);
                if (box.IsChecked == true) chosen.Add(id);
                Show();
                picked?.Invoke(chosen);
            };
        Show();
        var list = new StackPanel { Spacing = 2 };
        list.Children.AddRange(boxes);
        var flyout = new Flyout { Content = new ScrollViewer { MaxHeight = 320, Content = list }, Placement = PlacementMode.BottomEdgeAlignedLeft };
        flyout.Closed += (_, _) =>
        {
            if (closed is null || chosen.SequenceEqual(members) || closed([.. chosen])) return;
            // Refused (a group without names): the boxes show the list again.
            foreach (var box in boxes) box.IsChecked = members.Contains(((SharedPointName)box.Tag!).Id);
            chosen = [.. members];
            Show();
        };
        button.Flyout = flyout;
        return button;
    }

    private void ShowSharedNameUses()
    {
        if (DataContext is not MainViewModel model) return;
        var graph = ProjectDependencyService.Shared.Graph;
        foreach (var (entry, text) in _sharedNameUses)
        {
            var effects = SharedPointReaders.Effects(entry, model.TeamProfiles.Active.EffectiveSharedPointNames, graph);
            text.Text = Shared(graph.Incomplete ? "ReadersAtLeast" : "Readers", effects.Count);
            ToolTip.SetTip(text, effects.Count == 0 ? Shared("ReadersTip") : string.Join("\n", effects));
        }
    }

    private void OnAddSharedNameClick(object? sender, RoutedEventArgs e)
    {
        var name = SharedNameName.Text?.Trim() ?? "";
        IReadOnlyList<Guid>? members = _newSharedNameMembers.Count == 0 ? null : [.. _newSharedNameMembers];
        if (SaveSharedNames(list => [.. list, new SharedPointName(Guid.NewGuid(), name,
                members is null ? SharedPointNames.ParseAttributes(SharedNameAttributes.Text) : SharedPointNames.AttributesOf(list, members) ?? [], members)]))
            SharedNameName.Text = SharedNameAttributes.Text = "";
    }

    private bool SaveSharedNames(Func<IReadOnlyList<SharedPointName>, IReadOnlyList<SharedPointName>> change)
    {
        if (DataContext is not MainViewModel model) return false;
        var profiles = model.TeamProfiles;
        var saved = profiles.SaveSharedPointNames(profiles.Active.Id, change);
        SharedNameError.Text = saved ? "" : profiles.Status;
        // Not inside the event of a control that goes away with the old rows.
        if (saved) Dispatcher.UIThread.Post(() => { if (DataContext is MainViewModel now) LoadSharedNames(now.TeamProfiles.Active); });
        return saved;
    }
}
