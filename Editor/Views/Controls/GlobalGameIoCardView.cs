using System.ComponentModel;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Controls;

/// <summary>
/// #290: the Inspector's part for a Game I/O card with scope Global: what it uses, the project's globals of its kind to pick
/// from (one field searches them and takes a new name), and for a name that is not in the list Register in project, after
/// the names that are nearly the same.
/// </summary>
public sealed class GlobalGameIoCardView : UserControl
{
    private readonly GraphWorkspaceViewModel _graph;
    private readonly GraphNodeViewModel _node;
    private readonly StackPanel _state = new() { Spacing = 4 };
    private readonly TextBox _search = new();
    private readonly ListBox _list = new() { MaxHeight = 180 };
    private readonly Button _new = new() { HorizontalAlignment = HorizontalAlignment.Left };
    private readonly TextBlock _error = Line("");
    private bool _filling;

    private static string T(string key, params object[] values) => LocalizationService.Shared.Get("GlobalGameIo." + key, values);

    public GlobalGameIoCardView(GraphWorkspaceViewModel graph, GraphNodeViewModel node)
    {
        (_graph, _node) = (graph, node);
        _search.PlaceholderText = T("Search");
        AutomationProperties.SetName(_search, T("Search"));
        AutomationProperties.SetName(_list, T("Title"));
        _search.TextChanged += (_, _) => Fill();
        _search.KeyDown += (_, e) =>
        {
            if (e.Key != Key.Enter) return;
            e.Handled = true;
            if (_search.Text is { Length: > 0 } name) Do(() => _graph.UseGlobalName(_node, name));
        };
        _list.SelectionChanged += (_, _) =>
        {
            // Posted: using an entry fills the list again, which a list cannot take inside its own selection change.
            if (!_filling && _list.SelectedItem is ListBoxItem { Tag: GlobalGameIoEntry entry } && !IsUsed(entry))
                Avalonia.Threading.Dispatcher.UIThread.Post(() => Do(() => _graph.UseGlobal(_node, entry)));
        };
        _new.Click += (_, _) => Do(() => _graph.UseGlobalName(_node, _search.Text ?? ""));
        if (Application.Current?.TryFindResource("EffectErrorBrush", out var brush) == true) _error.Foreground = brush as Avalonia.Media.IBrush;
        var heading = Line(T("Title"));
        heading.Classes.Add("editor-heading");
        var border = new Border { Child = new StackPanel { Spacing = 6, Children = { heading, _state, _search, _new, _list, _error } } };
        border.Classes.Add("editor-card");
        Content = border;
        AttachedToVisualTree += (_, _) => { _node.PropertyChanged += OnNodeChanged; Refresh(); };
        DetachedFromVisualTree += (_, _) => _node.PropertyChanged -= OnNodeChanged;
        Refresh();
    }

    private void OnNodeChanged(object? sender, PropertyChangedEventArgs e)
    {
        if (e.PropertyName == nameof(GraphNodeViewModel.GlobalCard)) Refresh();
    }

    private void Do(Action action)
    {
        _error.Text = "";
        try
        {
            action();
            _search.Text = "";
        }
        catch (Exception ex) when (ex is InvalidDataException or InvalidOperationException) { _error.Text = ex.Message; }
        _error.IsVisible = _error.Text.Length > 0;
        Refresh();
    }

    private void Refresh()
    {
        IsVisible = _node.IsGlobalGameIo;
        IsEnabled = !_graph.IsReadOnly && !_node.IsLocked;
        _error.IsVisible = !string.IsNullOrEmpty(_error.Text);
        _state.Children.Clear();
        if (!IsVisible) return;
        var card = _node.GlobalCard;
        if (card is not { Name.Length: > 0 }) _state.Children.Add(Line(T("None")));
        else if (GlobalGameIoLowering.Problem(card) is { } problem) _state.Children.Add(Line(problem));
        else if (card.Entry is { } entry && !card.IsProvisional)
        {
            _state.Children.Add(Line(Describe(entry), strong: true));
            if (entry.Note is { Length: > 0 }) _state.Children.Add(Line(entry.Note));
        }
        else
        {
            _state.Children.Add(Line(T(card.IsProvisional ? "Provisional" : "Missing", card.Name)));
            var close = card.IsProvisional ? GlobalGameIo.Close(card.Name, card.Kind) : [];
            if (close.Count > 0)
            {
                var names = new WrapPanel();
                var question = Line(T("DidYouMean"));
                question.Margin = new Thickness(0, 0, 8, 0);
                question.VerticalAlignment = VerticalAlignment.Center;
                names.Children.Add(question);
                foreach (var near in close)
                {
                    var use = new Button { Content = near.Name, Margin = new Thickness(0, 0, 6, 0) };
                    use.Click += (_, _) => Do(() => _graph.UseGlobal(_node, near));
                    names.Children.Add(use);
                }
                _state.Children.Add(names);
            }
            var register = new Button { Content = T("Register"), HorizontalAlignment = HorizontalAlignment.Left };
            ToolTip.SetTip(register, T("RegisterTip"));
            register.Click += (_, _) => Do(() => _graph.RegisterGlobal(_node));
            _state.Children.Add(register);
        }
        Fill();
    }

    private void Fill()
    {
        if (GlobalGameIoCard.KindOf(_node.BaseDefinition.Kind) is not { } kind) return;
        var text = _search.Text?.Trim() ?? "";
        var entries = GlobalGameIo.Current.Where(entry => entry.Kind == kind && (text.Length == 0 ||
            entry.Name.Contains(text, StringComparison.OrdinalIgnoreCase) || entry.Note?.Contains(text, StringComparison.OrdinalIgnoreCase) == true))
            .OrderBy(entry => entry.Name, StringComparer.OrdinalIgnoreCase).ToArray();
        _filling = true;
        try
        {
            _list.ItemsSource = entries.Select(entry =>
            {
                var item = new ListBoxItem { Content = Describe(entry), Tag = entry };
                if (entry.Note is { Length: > 0 }) ToolTip.SetTip(item, entry.Note);
                return item;
            }).ToArray();
            _list.SelectedIndex = Array.FindIndex(entries, IsUsed);
        }
        finally { _filling = false; }
        _list.IsVisible = entries.Length > 0;
        _new.IsVisible = text.Length > 0 && GlobalGameIo.FindName(kind == GlobalGameIo.OutputSignal, text) is null;
        _new.IsEnabled = GlobalGameIo.IsValidName(text);
        _new.Content = GlobalGameIo.IsValidName(text) ? T("UseName", text) : T("BadName");
    }

    private bool IsUsed(GlobalGameIoEntry entry) => entry.Id != Guid.Empty && _node.GlobalCard?.Id == entry.Id;

    internal static string Describe(GlobalGameIoEntry entry) => entry.Name + "   " + TypeText(entry) +
        (entry.IsSignal ? "" : "   " + T("Initial", GlobalGameIo.InitialText(entry)));

    internal static string TypeText(GlobalGameIoEntry entry) => entry.TypeIndex is { } type
        ? LocalizationService.Shared.Get("Editor.Option.Property" + GlobalGameIo.TypeNames[type]) : T("NoValue");

    private static TextBlock Line(string text, bool strong = false) => new()
    {
        Text = text, TextWrapping = Avalonia.Media.TextWrapping.Wrap, FontWeight = strong ? Avalonia.Media.FontWeight.SemiBold : Avalonia.Media.FontWeight.Normal
    };
}
