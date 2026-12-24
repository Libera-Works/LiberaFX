using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media;
using LiberaFx.Converter.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Views.Gpu;

// The GPU particle's Constraints card (#108, #193, docs/design/constraints.md), shown in the Flow after Update: the
// solver that keeps distances between particles linked by ◆ topologies of this particle (Stretch, optional Bend), with
// pins from InvMass and Constraint Shapes (Plane, Sphere, Box).
// Every field commits one undoable "constraints" edit; invalid values come back as diagnostics in the status line.
public partial class GpuWorkspaceView
{
    private void AddConstraintsCard(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        var settings = vm.State.Program.Constraints;
        var editable = !vm.Graph.IsReadOnly;
        var panel = new StackPanel { Spacing = 6, Name = "ConstraintsCard" };
        panel.Children.Add(new TextBlock { Text = text.Get("Gpu.Constraints.Title"), FontWeight = FontWeight.SemiBold });
        var hint = new TextBlock { Text = text.Get("Gpu.Constraints.Hint"), TextWrapping = TextWrapping.Wrap, MaxWidth = 640 };
        hint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        panel.Children.Add(hint);
        if (settings is null)
        {
            var add = Button(text.Get("Gpu.Constraints.Add"), () =>
            {
                _selectedConstraints = true;
                _selectedLocalFields = false;
                _selectedRenderFlow = null;
                _selectedRibbonId = null;
                _selection = null;
                vm.Edit(new() { Action = "constraints", Constraints = new GpuConstraintSettings() });
            });
            add.Name = "ConstraintsAddButton";
            add.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
            add.IsEnabled = editable;
            panel.Children.Add(add);
        }
        else
        {
            var links = settings.StretchTopology.Trim().Length == 0 ? text.Get("Gpu.Constraints.NoLinks") : $"◆ {settings.StretchTopology.Trim()}";
            if (settings.BendTopology.Trim().Length > 0) links += $" + ◆ {settings.BendTopology.Trim()}";
            panel.Children.Add(new TextBlock
            {
                Text = $"{links} · {text.Get("Gpu.Constraints.Iterations")}: {settings.Iterations} · {text.Get("Gpu.Constraints.Substeps")}: {settings.Substeps}",
                TextWrapping = TextWrapping.Wrap,
                MaxWidth = 640
            });
            var costBlock = new TextBlock
            {
                Name = "ConstraintsCost",
                Text = text.Get("Gpu.Constraints.Cost", GpuConstraints.Cost(vm.State.Program).ToString("N0", CultureInfo.InvariantCulture)),
                TextWrapping = TextWrapping.Wrap,
                MaxWidth = 640
            };
            costBlock.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
            panel.Children.Add(costBlock);
        }
        var card = new Border
        {
            Child = panel,
            HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch,
            Margin = new Thickness(0, 0, 0, 4)
        };
        card.Classes.Add("flow-card");
        card.Classes.Add("clickable");
        if (_selectedConstraints) card.Classes.Add("selected");
        card.PointerPressed += (_, e) =>
        {
            if (!e.GetCurrentPoint(card).Properties.IsLeftButtonPressed) return;
            _selectedConstraints = true;
            _selectedLocalFields = false;
            _selectedRenderFlow = null;
            _selectedRibbonId = null;
            _selection = null;
            BuildInspector();
            BuildFlow();
            e.Handled = true;
        };
        if (settings is not null && editable)
        {
            var menu = new ContextMenu();
            var removeItem = new MenuItem { Header = text.Get("Gpu.Constraints.Remove") };
            removeItem.Click += (_, _) => Run(() => vm.Edit(new() { Action = "constraints-remove" }));
            menu.Items.Add(removeItem);
            card.ContextMenu = menu;
        }
        FlowPanel.Children.Add(card);
    }

    private void InspectConstraints(GpuWorkspaceViewModel vm)
    {
        var text = LocalizationService.Shared;
        SelectionLabel.Text = text.Get("Gpu.Constraints.Title");
        WritesSeparator.IsVisible = WritesHeading.IsVisible = WritesPanel.IsVisible = BindingsPanel.IsVisible = false;
        var settings = vm.State.Program.Constraints;
        var editable = !vm.Graph.IsReadOnly;

        var hint = new TextBlock { Text = text.Get("Gpu.Constraints.Hint"), TextWrapping = TextWrapping.Wrap };
        hint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(hint);

        if (settings is null)
        {
            var add = Button(text.Get("Gpu.Constraints.Add"), () => vm.Edit(new() { Action = "constraints", Constraints = new GpuConstraintSettings() }));
            add.Name = "ConstraintsAddButton";
            add.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
            add.IsEnabled = editable;
            NodeInspector.Children.Add(add);
            return;
        }

        void Commit(GpuConstraintSettings next) => Run(() => vm.Edit(new() { Action = "constraints", Constraints = next }));
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*"), ColumnSpacing = 8, RowSpacing = 6 };
        void Row(string label, Control editor, Grid? into = null)
        {
            var target = into ?? grid;
            var row = target.RowDefinitions.Count;
            target.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
            var caption = new TextBlock { Text = text.Get(label), VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
            Grid.SetRow(caption, row);
            Grid.SetRow(editor, row);
            Grid.SetColumn(editor, 1);
            editor.IsEnabled = editable;
            target.Children.Add(caption);
            target.Children.Add(editor);
        }
        TextBox Number(string name, double value, Func<double, GpuConstraintSettings> apply, bool whole = false)
        {
            var box = Controls.NumberDrag.Enable(new TextBox { Name = name, Text = NumberText.Show(value, CultureInfo.InvariantCulture) }, whole, minimum: 0);
            void Apply()
            {
                if (!NumberText.Read(box.Text, value, CultureInfo.InvariantCulture, out var parsed))
                {
                    Status.Text = text.Get("Gpu.Constraints.NumberRequired");
                    return;
                }
                if (parsed != value) Commit(apply(parsed));
            }
            box.LostFocus += (_, _) => Apply();
            box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Apply(); e.Handled = true; } };
            return box;
        }
        TextBox Name(string name, string value, Func<string, GpuConstraintSettings> apply)
        {
            var box = new TextBox { Name = name, Text = value, PlaceholderText = "◆" };
            void Apply()
            {
                var next = box.Text?.Trim() ?? "";
                if (next != value.Trim()) Commit(apply(next));
            }
            box.LostFocus += (_, _) => Apply();
            box.KeyDown += (_, e) => { if (e.Key == Key.Enter) { Apply(); e.Handled = true; } };
            return box;
        }
        Row("Gpu.Constraints.StretchTopology", Name("ConstraintsStretchTopology", settings.StretchTopology, v => settings with { StretchTopology = v }));
        Row("Gpu.Constraints.BendTopology", Name("ConstraintsBendTopology", settings.BendTopology, v => settings with { BendTopology = v }));
        Row("Gpu.Constraints.Iterations", Number("ConstraintsIterations", settings.Iterations, v => settings with { Iterations = (int)v }, whole: true));
        Row("Gpu.Constraints.Substeps", Number("ConstraintsSubsteps", settings.Substeps, v => settings with { Substeps = (int)v }, whole: true));
        Row("Gpu.Constraints.Compliance", Number("ConstraintsCompliance", settings.Compliance, v => settings with { Compliance = v }));
        if (settings.BendTopology.Trim().Length > 0)
            Row("Gpu.Constraints.BendCompliance", Number("ConstraintsBendCompliance", settings.BendCompliance, v => settings with { BendCompliance = v }));
        Row("Gpu.Constraints.Damping", Number("ConstraintsDamping", settings.Damping, v => settings with { Damping = v }));
        Row("Gpu.Constraints.BreakStretch", Number("ConstraintsBreakStretch", settings.BreakStretch, v => settings with { BreakStretch = v }));
        Row("Constraint.Parameter.CollideRadius", Number("ConstraintsCollideRadius", settings.CollideRadius, v => settings with { CollideRadius = v }));
        Row("Constraint.Parameter.CollideFriction", Number("ConstraintsCollideFriction", settings.CollideFriction, v => settings with { CollideFriction = v }));
        NodeInspector.Children.Add(grid);

        // The Constraint Shapes, a card each, in the order they push.
        for (var number = 0; number < settings.Shapes.Count; number++)
        {
            var index = number;
            var shape = settings.Shapes[index];
            GpuConstraintSettings With(ConstraintShapeSettings next) =>
                settings with { Shapes = [.. settings.Shapes.Select((item, at) => at == index ? next : item)] };
            var fields = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*"), ColumnSpacing = 8, RowSpacing = 6 };
            var kinds = new ComboBox
            {
                Name = $"ConstraintsShape{index}Kind",
                ItemsSource = new[] { text.Get("Constraint.Shape.Plane"), text.Get("Constraint.Shape.Sphere"), text.Get("Constraint.Shape.Box") },
                SelectedIndex = ConstraintShapes.Kinds.ToList().IndexOf(shape.Shape)
            };
            kinds.SelectionChanged += (_, _) =>
            {
                if (kinds.SelectedIndex >= 0 && ConstraintShapes.Kinds[kinds.SelectedIndex] != shape.Shape) Commit(With(shape with { Shape = ConstraintShapes.Kinds[kinds.SelectedIndex] }));
            };
            Row("Constraint.Shape.Shape", kinds, fields);
            void Vector(string label, string name, double[] value, Func<double[], ConstraintShapeSettings> apply)
            {
                var lanes = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*,*"), ColumnSpacing = 4 };
                for (var axis = 0; axis < 3; axis++)
                {
                    var lane = axis;
                    var box = Number($"ConstraintsShape{index}{name}{"XYZ"[axis]}", value.ElementAtOrDefault(axis),
                        v => With(apply([.. Enumerable.Range(0, 3).Select(i => i == lane ? v : value.ElementAtOrDefault(i))])));
                    Grid.SetColumn(box, axis);
                    lanes.Children.Add(box);
                }
                Row(label, lanes, fields);
            }
            if (shape.Shape == "plane")
            {
                Vector("Constraint.Shape.Normal", "Normal", shape.Normal, v => shape with { Normal = v });
                Row("Constraint.Shape.Offset", Number($"ConstraintsShape{index}Offset", shape.Offset, v => With(shape with { Offset = v })), fields);
            }
            else
            {
                Vector("Constraint.Shape.Center", "Center", shape.Center, v => shape with { Center = v });
                if (shape.Shape == "sphere")
                    Row("Constraint.Shape.Radius", Number($"ConstraintsShape{index}Radius", shape.Radius, v => With(shape with { Radius = v })), fields);
                else Vector("Constraint.Shape.HalfSize", "HalfSize", shape.HalfSize, v => shape with { HalfSize = v });
                var inside = new CheckBox { Name = $"ConstraintsShape{index}Inside", IsChecked = shape.Inside };
                inside.Click += (_, _) => Commit(With(shape with { Inside = inside.IsChecked == true }));
                Row("Constraint.Shape.Inside", inside, fields);
            }
            var drop = Button(text.Get("Gpu.Constraints.RemoveShape"), () => vm.Edit(new()
            {
                Action = "constraints", Constraints = settings with { Shapes = [.. settings.Shapes.Where((_, at) => at != index)] }
            }));
            drop.Name = $"ConstraintsShape{index}Remove";
            drop.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
            drop.IsEnabled = editable;
            var content = new StackPanel { Spacing = 6 };
            content.Children.Add(fields);
            content.Children.Add(drop);
            var shapeCard = new Border { Name = $"ConstraintsShape{index}", Child = content, Margin = new Thickness(0, 4, 0, 0) };
            shapeCard.Classes.Add("flow-card");
            NodeInspector.Children.Add(shapeCard);
        }
        var addShape = Button(text.Get("Gpu.Constraints.AddShape"), () => vm.Edit(new()
        {
            Action = "constraints", Constraints = settings with { Shapes = [.. settings.Shapes, new ConstraintShapeSettings()] }
        }));
        addShape.Name = "ConstraintsAddShapeButton";
        addShape.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
        addShape.IsEnabled = editable && settings.Shapes.Count < ConstraintShapes.Maximum;
        NodeInspector.Children.Add(addShape);
        var shapeHint = new TextBlock { Text = text.Get("Gpu.Constraints.ShapeHint", ConstraintShapes.Maximum), TextWrapping = TextWrapping.Wrap };
        shapeHint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(shapeHint);

        var cost = new TextBlock
        {
            Text = text.Get("Gpu.Constraints.Cost", GpuConstraints.Cost(vm.State.Program).ToString("N0", CultureInfo.InvariantCulture)),
            TextWrapping = TextWrapping.Wrap
        };
        cost.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(cost);

        var pinHint = new TextBlock { Text = text.Get("Gpu.Constraints.PinHint"), TextWrapping = TextWrapping.Wrap };
        pinHint.Bind(TextBlock.ForegroundProperty, new Avalonia.Markup.Xaml.MarkupExtensions.DynamicResourceExtension("EffectMutedForegroundBrush"));
        NodeInspector.Children.Add(pinHint);

        var remove = Button(text.Get("Gpu.Constraints.Remove"), () => vm.Edit(new() { Action = "constraints-remove" }));
        remove.Name = "ConstraintsRemoveButton";
        remove.HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Left;
        remove.IsEnabled = editable;
        NodeInspector.Children.Add(remove);
    }
}
