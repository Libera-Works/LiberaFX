using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Views.Graph;

/// <summary>The reader whose shape and pick an <see cref="EmitShapeEditor"/> edits.</summary>
/// <param name="Read">The name of the shape and the pick.</param>
/// <param name="Choose">Sets another shape by its name.</param>
/// <param name="SetPick">Sets the pick.</param>
/// <param name="Use">The document in which the reader uses this shape and, when given, this pick.</param>
/// <param name="Others">Choices before the named shapes, with what choosing one does; the current one is marked.</param>
internal sealed record EmitShapeTarget(Func<(string Shape, string Pick)> Read, Action<string> Choose, Action<string> SetPick,
    Func<GraphSnapshot, string, string?, GraphSnapshot> Use, Func<bool> Editable, Func<IReadOnlyList<(string Name, bool Current, Action Choose)>>? Others = null);

/// <summary>
/// Emit from Shape (#192) for the node of a CPU Spawn and the Spawn step of a GPU particle: the shapes of the Attribute Graph
/// and new ones, the size of a shape right here, and the picks. A pick that does not fit stays in sight, grey, with its reason.
/// </summary>
internal sealed class EmitShapeEditor : StackPanel
{
    private const double InputHeight = 26;
    private readonly GraphWorkspaceViewModel _graph;
    private readonly EmitShapeTarget _target;
    private readonly bool _shape, _pick;
    private string _shown = "";

    /// <summary>The editor of the shape, of the pick, or of both.</summary>
    public EmitShapeEditor(GraphWorkspaceViewModel graph, EmitShapeTarget target, bool shape = true, bool pick = true)
    {
        (_graph, _target, _shape, _pick) = (graph, target, shape, pick);
        Spacing = 4;
        Build();
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        PointSetCardStats.Changed += OnStats;
        _graph.History.StateChanged += OnHistory;
        Build();
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        PointSetCardStats.Changed -= OnStats;
        _graph.History.StateChanged -= OnHistory;
        base.OnDetachedFromVisualTree(e);
    }

    private void OnStats() => Dispatcher.UIThread.Post(Build);
    private void OnHistory(object? sender, EventArgs e) => Dispatcher.UIThread.Post(Build);

    /// <summary>Builds the fields anew when something they show has changed.</summary>
    public void Build()
    {
        var text = LocalizationService.Shared;
        (string Shape, string Pick) current;
        try { current = _target.Read(); }
        catch (Exception error) when (error is InvalidOperationException or ArgumentException) { return; } // the reader was removed
        var (name, pick) = current;
        var source = _graph.EmitSourceOf(name);
        var card = _shape ? _graph.ShapeCardOf(name) : null;
        var names = _shape ? _graph.PointSetNames() : [];
        var uses = card is null ? 0 : _graph.PointSetUses(name);
        var editable = _target.Editable();
        var others = _shape ? _target.Others?.Invoke() ?? [] : [];
        var shown = string.Join('\n', [name, pick, source?.Ability.ToString() ?? "", source?.Imported.ToString() ?? "", source?.Bare?.ToString() ?? "", source?.Modified.ToString() ?? "",
            card is { } c ? c.Recipe.Shape + ":" + ShapeCards.IsStanding(c.Recipe) + string.Join(',', c.Recipe.Size) : "", uses.ToString(CultureInfo.InvariantCulture), editable.ToString(),
            text.SelectedLanguage?.Id ?? "", .. names, .. others.Select(item => item.Name + item.Current)]);
        if (shown == _shown) return;
        // A number that is being typed goes on; the fields follow when it is set.
        if (this.GetVisualDescendants().OfType<TextBox>().Any(box => box.IsKeyboardFocusWithin && box.Text != box.Tag as string)) return;
        _shown = shown;
        var focused = (TopLevel.GetTopLevel(this)?.FocusManager?.GetFocusedElement() as Control) is { } control && this.IsVisualAncestorOf(control)
            ? AutomationProperties.GetAutomationId(control) : null;
        Children.Clear();
        if (_shape)
        {
            Children.Add(ShapeRow(name, names, others, source, editable));
            if (name.Length > 0 && source is null) Children.Add(Note(text.Get("PointSet.EmitMissing", name), error: true));
            if (card is { } shape) Children.Add(SizeRow(name, shape.Recipe, uses, editable));
        }
        if (_pick && (_target.Others is null || name.Length > 0)) AddPicks(source, pick, editable);
        if (focused is { Length: > 0 })
            Dispatcher.UIThread.Post(() => this.GetVisualDescendants().OfType<Control>().FirstOrDefault(item => AutomationProperties.GetAutomationId(item) == focused)?.Focus());
    }

    private Control ShapeRow(string name, IReadOnlyList<string> names, IReadOnlyList<(string Name, bool Current, Action Choose)> others, EmitSource? source, bool editable)
    {
        var text = LocalizationService.Shared;
        var choices = new List<(string Label, Action Choose)>();
        choices.AddRange(others.Select(item => (item.Name, item.Choose)));
        if (others.Count == 0) choices.Add((text.Get("PointSet.None"), () => _target.Choose("")));
        var selected = others.Count == 0 ? 0 : others.ToList().FindIndex(item => item.Current);
        foreach (var set in name.Length == 0 || names.Contains(name, StringComparer.Ordinal) ? names : [.. names, name]) // one that is gone stays in sight
        {
            if (set == name) selected = choices.Count;
            choices.Add((set, () => _target.Choose(set)));
        }
        foreach (var shape in new[] { "Sphere", "Box", "Disk" })
            choices.Add((text.Get("PointSet.EmitNew", LayerFlowView.ShapeText(shape)), () =>
                _graph.AddShapeFor(shape, (root, made) => _target.Use(root, made, shape == "Disk" ? "edge" : "inside"))));
        var list = new ComboBox
        {
            ItemsSource = choices.Select(choice => choice.Label).ToArray(), SelectedIndex = selected, IsEnabled = editable,
            HorizontalAlignment = HorizontalAlignment.Stretch, MinHeight = InputHeight
        };
        AutomationProperties.SetName(list, text.Get("PointSet.EmitShape"));
        AutomationProperties.SetAutomationId(list, "EmitShape.Shape");
        list.SelectionChanged += (_, _) =>
        {
            if (list.SelectedIndex >= 0 && list.SelectedIndex != selected) Do(choices[list.SelectedIndex].Choose);
        };
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 6, Children = { list } };
        if (source?.Ability is { } ability)
        {
            var chip = LayerFlowView.AbilityChip(ability);
            Grid.SetColumn(chip, 1);
            row.Children.Add(chip);
        }
        return row;
    }

    // The size of the shape, which every reader of it shares: with more than one, the row says so and offers a copy.
    private Control SizeRow(string name, ProceduralRecipe recipe, int uses, bool editable)
    {
        var text = LocalizationService.Shared;
        var size = recipe.Size;
        var round = ShapeCards.IsRound(recipe);
        var fields = new Grid { ColumnDefinitions = new ColumnDefinitions(round ? "Auto,*,Auto" : "Auto,*,*,*,Auto"), ColumnSpacing = 4 };
        fields.Children.Add(new TextBlock { Text = text.Get(round ? "Layers.Shape.Radius" : "Procedural.Size"), VerticalAlignment = VerticalAlignment.Center });
        void Add(string id, string label, float value, int column, Func<float, ProceduralRecipe, ProceduralRecipe> set)
        {
            var field = Field("EmitShape." + id, label, value, editable, number => _graph.EditShapeCard(name, old => set(number, old)));
            Grid.SetColumn(field, column);
            fields.Children.Add(field);
        }
        if (round) Add("Radius", text.Get("Layers.Shape.Radius"), size[0] / 2, 1, (radius, old) => ShapeCards.WithRadius(old, radius));
        else
            for (var axis = 0; axis < 3; axis++)
            {
                var lane = axis;
                Add("Size" + "XYZ"[axis], text.Get("Procedural.Size") + " " + "XYZ"[axis], size[axis], axis + 1, (side, old) =>
                {
                    var next = (float[])old.Size.Clone();
                    next[lane] = side;
                    return old with { Size = next };
                });
            }
        if (ShapeCards.IsCircle(recipe))
        {
            var facing = LayerFlowView.FacingBox(recipe, editable, "EmitShape.Facing", standing => Do(() => _graph.EditShapeCard(name, old => ShapeCards.WithStanding(old, standing))));
            Grid.SetColumn(facing, round ? 2 : 4);
            fields.Children.Add(facing);
        }
        if (uses < 2) return fields;
        var copy = new Button { Content = text.Get("PointSet.EmitCopy"), MinHeight = InputHeight, Padding = new Thickness(8, 2), IsEnabled = editable };
        ToolTip.SetTip(copy, text.Get("PointSet.EmitCopy.Tip"));
        AutomationProperties.SetAutomationId(copy, "EmitShape.Copy");
        copy.Click += (_, _) => Do(() => _graph.CopyShapeFor(name, (root, made) => _target.Use(root, made, null)));
        var shared = Note(text.Get("PointSet.EmitUses", uses), error: false);
        shared.VerticalAlignment = VerticalAlignment.Center;
        return new StackPanel
        {
            Spacing = 4,
            Children = { fields, new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Children = { shared, copy } } }
        };
    }

    private void AddPicks(EmitSource? source, string pick, bool editable)
    {
        var text = LocalizationService.Shared;
        var row = new WrapPanel { ItemWidth = 84, LineSpacing = 2 };
        var reasons = new Dictionary<EmitPick, string>();
        foreach (var value in new[] { EmitPick.Inside, EmitPick.Surface, EmitPick.Edge, EmitPick.Points })
        {
            var id = EmitShapes.Picks[(int)value];
            var label = text.Get("PointSet.Pick." + value);
            if (source is not null && EmitShapes.Refusal(source, value) is { } reason) reasons.Add(value, text.Get("PointSet.PickNo." + reason, source.Name));
            var fits = !reasons.TryGetValue(value, out var why);
            var button = new RadioButton { Content = label, IsChecked = id == pick, IsEnabled = editable && fits, MinHeight = InputHeight, GroupName = "Pick" + GetHashCode() };
            ToolTip.SetTip(button, why ?? text.Get($"PointSet.Pick.{value}.Tip"));
            ToolTip.SetShowOnDisabled(button, true);
            AutomationProperties.SetName(button, label);
            AutomationProperties.SetAutomationId(button, "EmitShape.Pick." + id);
            if (why is not null) AutomationProperties.SetHelpText(button, why);
            button.IsCheckedChanged += (_, _) => { if (button.IsChecked == true && id != _target.Read().Pick) Do(() => _target.SetPick(id)); };
            row.Children.Add(button);
        }
        Children.Add(row);
        // The reason of the pick in use stops the export; that of Inside is the one that is asked for most.
        if (Array.IndexOf(EmitShapes.Picks, pick) is var index and >= 0 && reasons.TryGetValue((EmitPick)index, out var stop)) Children.Add(Note(stop, error: true));
        else if (reasons.TryGetValue(EmitPick.Inside, out var inside)) Children.Add(Note(text.Get("PointSet.Pick.Inside") + ": " + inside, error: false));
    }

    private static TextBlock Note(string text, bool error) => new()
    {
        Text = text, TextWrapping = TextWrapping.Wrap, FontSize = 11, Foreground = LayerFlowView.ThemeBrush(error ? "EffectErrorBrush" : "EffectMutedForegroundBrush")
    };

    private void Do(Action edit)
    {
        _graph.RunAuthoringAction(edit);
        _shown = ""; // a refused edit shows the old value again
        Dispatcher.UIThread.Post(Build);
    }

    private TextBox Field(string id, string label, float value, bool editable, Action<float> set)
    {
        var text = value.ToString("0.#####", CultureInfo.InvariantCulture);
        var box = new TextBox { Text = text, Tag = text, MinHeight = InputHeight, Height = InputHeight, MinWidth = 0, Padding = new Thickness(5, 3), IsReadOnly = !editable,
            VerticalContentAlignment = VerticalAlignment.Center };
        AutomationProperties.SetName(box, label);
        AutomationProperties.SetAutomationId(box, id);
        ToolTip.SetTip(box, label);
        Controls.NumberDrag.Enable(box, minimum: 0);
        var committed = text;
        void Commit()
        {
            var next = box.Text ?? "";
            if (next == committed || !editable) return;
            box.Tag = committed = next;
            Do(() => set(float.TryParse(next, NumberStyles.Float, CultureInfo.InvariantCulture, out var number) && float.IsFinite(number) && number >= 0
                ? number : throw new ArgumentException(LocalizationService.Shared.Get("Procedural.Invalid"))));
        }
        box.LostFocus += (_, _) => Commit();
        box.KeyDown += (_, e) =>
        {
            if (e.Key == Key.Enter) { Commit(); e.Handled = true; }
            else if (e.Key == Key.Escape) { box.Text = committed; e.Handled = true; Build(); }
        };
        return box;
    }
}
