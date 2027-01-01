using System.Globalization;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.CardPictures;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Models.Appearance;

namespace LiberaFx.Views.Graph;

// The shape card (#192): a Procedural Model of the Attribute Graph with its first page on the front — the name of its
// Point Set, the shape, its size, segments and modifiers, a picture and what the shape can do. The rest is in its graph.
public sealed partial class LayerFlowView
{
    private const double TextCardHeight = 186;

    // Five rows of inputs or buttons, the shape and its segments beside the picture, and the texts and gaps.
    private static double ShapeCardHeight => 98 + 5 * InputHeight + Math.Max(ThumbnailHeight, 2 * InputHeight + 4);

    private static double InputHeight => Application.Current?.TryGetResource("EditorInputGrownHeight", null, out var value) == true && value is double height ? height : InputSize.Height;

    private static bool IsShape(GraphNodeViewModel node) => ProceduralResourceSchema.Name(node.Definition.Kind) == "ProceduralModel";

    private double HeightOf(GraphNodeViewModel node) => _graph is { } fields && IsFieldGraph(fields) ? FieldCardHeight(fields, node) : _graph?.IsAttributeLayer != true ? CardHeight :
        IsShape(node) ? ShapeCardHeight : GraphWorkspaceViewModel.IsText(node.Definition.Kind) ? TextCardHeight : CardHeight;

    /// <summary>The name of a shape as the cards and menus say it: a Disk is a Circle here.</summary>
    internal static string ShapeText(string shape) => LocalizationService.Shared.Get(shape == "Disk" ? "Layers.Shape.Circle" : "Procedural.Shape." + shape);

    internal static string AbilityText(ShapeAbility ability) => LocalizationService.Shared.Get("Layers.Ability." + Mark(ability));

    // Open and Folded are surfaces: only the reason that greys Inside differs.
    internal static string Mark(ShapeAbility ability) => ability switch
    {
        ShapeAbility.Solid => "Solid", ShapeAbility.Lines => "Lines", ShapeAbility.Points => "Points", _ => "Surface"
    };

    /// <summary>The mark of a source: a small word with its meaning as the tip.</summary>
    internal static Control AbilityChip(ShapeAbility ability)
    {
        var chip = new Border
        {
            CornerRadius = new CornerRadius(8), BorderThickness = new Thickness(1), Padding = new Thickness(7, 1),
            BorderBrush = ThemeBrush("EffectBorderBrush"), VerticalAlignment = VerticalAlignment.Center,
            Child = new TextBlock { Text = AbilityText(ability), FontSize = 11, Foreground = ThemeBrush("EffectMutedForegroundBrush") }
        };
        ToolTip.SetTip(chip, LocalizationService.Shared.Get($"Layers.Ability.{Mark(ability)}.Tip"));
        AutomationProperties.SetAutomationId(chip, "ShapeAbility");
        return chip;
    }

    // What the points that leave a card can do: the mark of the source they come from.
    private static ShapeAbility? AbilityAt(GraphSnapshot graph, Guid card)
    {
        try
        {
            // A card that takes no points is a source itself.
            var self = graph.Nodes.FirstOrDefault(node => node.Id == card);
            if (self is not null && GraphNodeDefinition.Find(self.Kind)?.InputPorts?.Any(port => port.Id == "model") == true) self = null;
            return (self ?? PointSetTable.Source(graph, card)?.Source) is { } source ? EmitShapes.AbilityOf(source, model => PointSetCardStats.Get(model)?.Ability) : null;
        }
        catch (InvalidDataException) { return null; } // an unfinished chain has no mark
    }

    // The form of a wire says the same as the mark: thick for a solid, a line for a surface, dashes for lines, dots for points.
    private static void MarkWire(Avalonia.Controls.Shapes.Path wire, ShapeAbility? ability)
    {
        if (ability is not { } known) return;
        switch (Mark(known))
        {
            case "Solid": wire.StrokeThickness += 2; break;
            case "Lines": wire.StrokeDashArray = [5, 3]; break;
            case "Points": wire.StrokeDashArray = [.1, 2.5]; wire.StrokeLineCap = PenLineCap.Round; wire.StrokeThickness += 1; break;
        }
    }

    private void AddShapeDetails(GraphWorkspaceViewModel graph, GraphNodeViewModel node, GraphNodeSnapshot model, StackPanel body)
    {
        var text = LocalizationService.Shared;
        var editable = !graph.IsReadOnly && !node.IsLocked;
        var stats = PointSetCardStats.Get(model);
        body.Children.Clear();
        // A press inside a field edits it; it does not select the card, which would build it anew. Its keys are its own.
        body.PointerPressed += (_, e) =>
        {
            if (e.Source is Visual hit && (hit.FindAncestorOfType<TextBox>(true) is not null || hit.FindAncestorOfType<ComboBox>(true) is not null)) e.Handled = true;
        };
        body.KeyDown += (_, e) => { if (e.Source is TextBox or ComboBox) e.Handled = true; };

        var top = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 6 };
        top.Children.Add(Field(node, "Name", ShapeCards.Name(model), editable, value =>
        {
            var name = value.Trim();
            if (name.Length > 0 && graph.PointSetNames().Contains(name, StringComparer.Ordinal))
                throw new InvalidOperationException(text.Get("Layers.Shape.NameTaken", name));
            graph.SetParameter(node, ShapeCards.NameParameter, System.Text.Json.JsonSerializer.SerializeToElement(name));
        }, text.Get("Layers.Shape.Name"), text.Get("Layers.Shape.Name.Tip")));
        if (stats is not null)
        {
            var chip = AbilityChip(stats.Ability);
            Grid.SetColumn(chip, 1);
            top.Children.Add(chip);
        }
        body.Children.Add(top);

        ProceduralRecipe? recipe = null;
        IReadOnlyList<GeometryRow> rows = [];
        try { recipe = ProceduralResourceSchema.ReadEffective(model); rows = ProceduralGeometryGraph.Rows(recipe); }
        catch (InvalidDataException) { } // a graph that cannot compile yet: only the button to open it
        // A card shows one line that starts with a shape; a graph with branches or a Sweep is edited where it is seen whole.
        var simple = recipe is { GeometryRows: null } && rows.Count > 0 && rows[0].Shape is not null;
        var middle = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), MinHeight = ThumbnailHeight };
        middle.Children.Add(simple ? ShapeFields(graph, node, recipe!, editable) : new TextBlock
        {
            Text = text.Get("Layers.Shape.Graph", rows.Count), TextWrapping = TextWrapping.Wrap, Foreground = ThemeBrush("EffectMutedForegroundBrush")
        });
        var picture = Thumbnail(new(ReferencedKind.Points, "", model));
        ToolTip.SetTip(picture, text.Get("Layers.Card.OpenViewer"));
        Grid.SetColumn(picture, 1);
        middle.Children.Add(picture);
        body.Children.Add(middle);
        if (simple)
        {
            body.Children.Add(SizeFields(graph, node, recipe!, editable));
            body.Children.Add(ModifierChips(graph, node, model, recipe!, editable));
        }
        var moves = rows.Count > 0 && GeometryBudget.Changing(rows, _ => 0)[^1];
        body.Children.Add(new TextBlock
        {
            Text = (stats is null ? text.Get("Layers.Card.Computing") : text.Get("Layers.Card.Points", stats.Points, stats.Primitives)) +
                (moves ? "\n" + text.Get("Layers.Shape.Moves") : ""),
            TextWrapping = TextWrapping.Wrap, MaxHeight = 50, FontSize = 11, Foreground = ThemeBrush("EffectMutedForegroundBrush")
        });
        var open = new Button { Content = text.Get("Layers.Shape.Open"), Padding = new Thickness(8, 2), MinHeight = InputSize.Height };
        ToolTip.SetTip(open, text.Get("Layers.Shape.Open.Tip"));
        open.Click += (_, e) => { graph.OpenProceduralEditor(node); e.Handled = true; };
        var tags = new Button { Content = text.Get("Layers.Card.Tags"), Padding = new Thickness(8, 2), MinHeight = InputSize.Height, IsEnabled = editable };
        tags.Click += (_, e) => { ShowTags(graph, node, tags); e.Handled = true; };
        ToolTip.SetTip(tags, graph.NodeTags(node.Id) is { Count: > 0 } own ? "# " + string.Join(", ", own) : text.Get("Layers.Card.NoTags"));
        body.Children.Add(new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6, Children = { open, tags } });
    }

    private Control ShapeFields(GraphWorkspaceViewModel graph, GraphNodeViewModel node, ProceduralRecipe recipe, bool editable)
    {
        var text = LocalizationService.Shared;
        var names = ShapeCards.Common.Concat(ProceduralResourceSchema.ShapeNames.Except(ShapeCards.Common)).ToArray();
        var shapes = new ComboBox
        {
            ItemsSource = names.Select(ShapeText).ToArray(), SelectedIndex = Array.IndexOf(names, ProceduralResourceSchema.ShapeNames[recipe.Shape]),
            HorizontalAlignment = HorizontalAlignment.Stretch, IsEnabled = editable
        };
        AutomationProperties.SetName(shapes, text.Get("Procedural.Shape"));
        AutomationProperties.SetAutomationId(shapes, FieldId(node, "Shape"));
        shapes.SelectionChanged += (_, _) =>
        {
            if (shapes.SelectedIndex < 0) return;
            var next = names[shapes.SelectedIndex];
            if (next != ProceduralResourceSchema.ShapeNames[recipe.Shape]) Choose(graph, node, ShapeCards.WithShape(recipe, next));
        };
        var segments = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,*"), ColumnSpacing = 3 };
        segments.Children.Add(Controls.NumberDrag.Enable(Field(node, "SegmentsU", recipe.SegmentsU.ToString(CultureInfo.InvariantCulture), editable,
            value => Save(graph, node, recipe with { SegmentsU = Whole(value, 256) }), text.Get("Procedural.SegmentsU")), whole: true, 1, 256));
        var times = new TextBlock { Text = "×", VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(times, 1);
        segments.Children.Add(times);
        var rows = Field(node, "SegmentsV", recipe.SegmentsV.ToString(CultureInfo.InvariantCulture), editable && !ShapeCards.IsEven(ProceduralResourceSchema.ShapeNames[recipe.Shape]),
            value => Save(graph, node, recipe with { SegmentsV = Whole(value, 128) }), text.Get("Procedural.SegmentsV"));
        Controls.NumberDrag.Enable(rows, whole: true, 1, 128);
        Grid.SetColumn(rows, 2);
        segments.Children.Add(rows);
        return new StackPanel { Spacing = 4, Children = { shapes, segments } };
    }

    // A Sphere and a Circle have a radius while they are round; everything else a size on each axis.
    private Control SizeFields(GraphWorkspaceViewModel graph, GraphNodeViewModel node, ProceduralRecipe recipe, bool editable)
    {
        var text = LocalizationService.Shared;
        var size = recipe.Size;
        var round = ShapeCards.IsRound(recipe);
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions(round ? "Auto,*,Auto" : "Auto,*,*,*,Auto"), ColumnSpacing = 4 };
        grid.Children.Add(new TextBlock { Text = text.Get(round ? "Layers.Shape.Radius" : "Procedural.Size"), VerticalAlignment = VerticalAlignment.Center });
        if (round)
        {
            var radius = Field(node, "Radius", Format(size[0] / 2), editable,
                value => Save(graph, node, ShapeCards.WithRadius(recipe, Number(value))), text.Get("Layers.Shape.Radius"));
            Controls.NumberDrag.Enable(radius, minimum: 0);
            Grid.SetColumn(radius, 1);
            grid.Children.Add(radius);
        }
        else
            for (var axis = 0; axis < 3; axis++)
            {
                var lane = axis;
                var box = Field(node, "Size" + "XYZ"[axis], Format(size[axis]), editable, value =>
                {
                    var next = (float[])size.Clone();
                    next[lane] = Number(value);
                    Save(graph, node, recipe with { Size = next });
                }, text.Get("Procedural.Size") + " " + "XYZ"[axis]);
                Controls.NumberDrag.Enable(box, minimum: 0);
                Grid.SetColumn(box, axis + 1);
                grid.Children.Add(box);
            }
        if (ShapeCards.IsCircle(recipe))
        {
            var facing = FacingBox(recipe, editable, FieldId(node, "Facing"), standing => Choose(graph, node, ShapeCards.WithStanding(recipe, standing)));
            Grid.SetColumn(facing, round ? 2 : 4);
            grid.Children.Add(facing);
        }
        return grid;
    }

    /// <summary>Up or Forward: how a Circle lies. The list says it, so it needs no label beside it.</summary>
    internal static ComboBox FacingBox(ProceduralRecipe recipe, bool editable, string id, Action<bool> set)
    {
        var text = LocalizationService.Shared;
        var standing = ShapeCards.IsStanding(recipe);
        var box = new ComboBox
        {
            ItemsSource = new[] { text.Get("Layers.Shape.Facing.Up"), text.Get("Layers.Shape.Facing.Forward") }, SelectedIndex = standing ? 1 : 0,
            IsEnabled = editable
        };
        ToolTip.SetTip(box, text.Get("Layers.Shape.Facing.Tip"));
        AutomationProperties.SetName(box, text.Get("Layers.Shape.Facing"));
        AutomationProperties.SetAutomationId(box, id);
        box.SelectionChanged += (_, _) => { if (box.SelectedIndex >= 0 && box.SelectedIndex == 1 != standing) set(box.SelectedIndex == 1); };
        return box;
    }

    // The modifiers in their order. A press opens a small menu; their values are in the graph, one button below.
    private static Control ModifierChips(GraphWorkspaceViewModel graph, GraphNodeViewModel node, GraphNodeSnapshot model, ProceduralRecipe recipe, bool editable)
    {
        var text = LocalizationService.Shared;
        var wrap = new WrapPanel { ItemSpacing = 4, LineSpacing = 4 };
        foreach (var modifier in recipe.Modifiers.Skip(ShapeCards.IsStanding(recipe) ? 1 : 0)) // the Facing setting is not shown twice
        {
            var name = text.Get("Procedural.Modifier." + ProceduralResourceSchema.ModifierNames[modifier.Kind]);
            var off = (modifier.Flags & 1) == 0;
            var chip = new Button { Content = name, Padding = new Thickness(6, 1), MinHeight = InputSize.Height, Opacity = off ? .5 : 1 };
            AutomationProperties.SetName(chip, name);
            var menu = new MenuFlyout();
            var edit = new MenuItem { Header = text.Get("Layers.Shape.Modifier.Edit") };
            edit.Click += (_, _) => graph.OpenProceduralEditor(node);
            menu.Items.Add(edit);
            var toggle = new MenuItem { Header = text.Get(off ? "Layers.Shape.Modifier.On" : "Layers.Shape.Modifier.Off"), IsEnabled = editable };
            toggle.Click += (_, _) => Choose(graph, node, recipe with
            {
                Modifiers = [.. recipe.Modifiers.Select(item => item.Id == modifier.Id ? item with { Flags = item.Flags ^ 1u } : item)]
            });
            menu.Items.Add(toggle);
            var remove = new MenuItem { Header = text.Get("Layers.Context.Delete"), IsEnabled = editable };
            remove.Click += (_, _) => graph.RunAuthoringAction(() => graph.ApplyProceduralGraph(node, GeometryGraphEdits.Remove(model.ChildGraph!, modifier.Id)));
            menu.Items.Add(remove);
            chip.Flyout = menu;
            wrap.Children.Add(chip);
        }
        var add = new Button { Content = recipe.Modifiers.Length == (ShapeCards.IsStanding(recipe) ? 1 : 0) ? "+ " + text.Get("Layers.Shape.Modifier") : "+", Padding = new Thickness(6, 1),
            MinHeight = InputSize.Height, IsEnabled = editable };
        AutomationProperties.SetName(add, text.Get("Layers.Shape.Modifier"));
        var kinds = new MenuFlyout();
        for (var kind = 0; kind < ProceduralResourceSchema.ModifierNames.Length; kind++)
        {
            var captured = kind;
            var item = new MenuItem { Header = text.Get("Procedural.Modifier." + ProceduralResourceSchema.ModifierNames[kind]) };
            ToolTip.SetTip(item, text.Get("Procedural.ModifierDesc." + ProceduralResourceSchema.ModifierNames[kind]));
            item.Click += (_, _) => Choose(graph, node, recipe with { Modifiers = [.. recipe.Modifiers, ProceduralGeometryGraph.CreateModifier(captured)] });
            kinds.Items.Add(item);
        }
        add.Flyout = kinds;
        wrap.Children.Add(add);
        return new ScrollViewer { Content = wrap, Height = 2 * InputHeight + 4, HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled };
    }

    private static void Save(GraphWorkspaceViewModel graph, GraphNodeViewModel node, ProceduralRecipe recipe)
    {
        try { graph.ApplyProceduralRecipe(node, recipe); }
        catch (InvalidDataException error) { throw new InvalidOperationException(error.Message, error); } // what the status line shows
    }

    private static void Choose(GraphWorkspaceViewModel graph, GraphNodeViewModel node, ProceduralRecipe recipe) =>
        graph.RunAuthoringAction(() => Save(graph, node, recipe));

    internal static string FieldId(GraphNodeViewModel node, string field) => $"Shape.{field}.{node.Id:N}";
    private static string Format(double value) => NumberText.Show(value, 5, CultureInfo.InvariantCulture);

    private static float Number(string text) => float.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out var value) && float.IsFinite(value) && value >= 0
        ? value : throw new ArgumentException(LocalizationService.Shared.Get("Procedural.Invalid"));

    private static uint Whole(string text, uint maximum) => uint.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out var value) && value >= 1 && value <= maximum
        ? value : throw new ArgumentException(LocalizationService.Shared.Get("Procedural.IntegerRange"));

    // A text field that sets its value on Enter or when it is left. A value that is refused goes back, with the reason in the status line.
    private TextBox Field(GraphNodeViewModel node, string id, string value, bool editable, Action<string> set, string label, string? tip = null)
    {
        var box = new TextBox
        {
            Text = value, Tag = value, MinWidth = 0, IsReadOnly = !editable,
            PlaceholderText = label
        };
        AutomationProperties.SetName(box, label);
        AutomationProperties.SetAutomationId(box, FieldId(node, id));
        ToolTip.SetTip(box, tip ?? label);
        var committed = value;
        void Commit()
        {
            var next = box.Text ?? "";
            // Building the cards anew takes the keyboard away from this field too: what is typed goes on in the new one.
            if (next == committed || !editable || _rebuilding) return;
            box.Tag = committed = next;
            node.Workspace.RunAuthoringAction(() =>
            {
                try { set(next); }
                catch { box.Tag = box.Text = committed = value; throw; }
            });
        }
        box.LostFocus += (_, _) => Commit();
        box.KeyDown += (_, e) =>
        {
            if (e.Key == Key.Enter) { Commit(); e.Handled = true; }
            else if (e.Key == Key.Escape) { box.Text = committed; e.Handled = true; }
        };
        return box;
    }

    private bool _rebuilding;

    // What a field had when the cards are built anew: the text that is not set yet, and where the caret stands.
    private sealed record FieldState(string Id, string? Text, int Caret, int SelectionStart, int SelectionEnd);

    // A refresh builds the cards anew: the field that had the keyboard gets it back, with the text and the caret.
    private FieldState? FocusedField() => TopLevel.GetTopLevel(this)?.FocusManager?.GetFocusedElement() is Control control && _canvas.IsVisualAncestorOf(control) &&
        AutomationProperties.GetAutomationId(control) is { } id && id.StartsWith("Shape.", StringComparison.Ordinal)
            ? control is TextBox box ? new(id, box.Text != (box.Tag as string) ? box.Text : null, box.CaretIndex, box.SelectionStart, box.SelectionEnd) : new(id, null, 0, 0, 0) : null;

    private void FocusField(FieldState? state)
    {
        if (state is not { Id: var id }) return;
        _canvas.UpdateLayout();
        if (_canvas.GetVisualDescendants().OfType<Control>().FirstOrDefault(control => AutomationProperties.GetAutomationId(control) == id) is not { } field) return;
        field.Focus();
        if (field is not TextBox box) return;
        if (state.Text is { } typed) box.Text = typed;
        box.CaretIndex = state.Caret;
        box.SelectionStart = state.SelectionStart;
        box.SelectionEnd = state.SelectionEnd;
    }

    // Add Node ▸ Shape: the common ones, and the others under More.
    private static MenuItem ShapeMenu(GraphWorkspaceViewModel graph, Point at)
    {
        var text = LocalizationService.Shared;
        var menu = new MenuItem { Header = text.Get("Layers.Shape.Add") };
        MenuItem Item(string shape)
        {
            var item = new MenuItem { Header = ShapeText(shape) };
            item.Click += (_, _) => graph.RunAuthoringAction(() =>
                graph.CreateShape(shape, graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.X) + 240, at.Y));
            return item;
        }
        foreach (var shape in ShapeCards.Common) menu.Items.Add(Item(shape));
        menu.Items.Add(new Separator());
        var more = new MenuItem { Header = text.Get("Layers.Shape.More") };
        foreach (var shape in ProceduralResourceSchema.ShapeNames.Except(ShapeCards.Common)) more.Items.Add(Item(shape));
        menu.Items.Add(more);
        return menu;
    }
}
