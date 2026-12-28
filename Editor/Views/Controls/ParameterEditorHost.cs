using Avalonia;
using Avalonia.Controls;
using Avalonia.Automation;
using Avalonia.Controls.Primitives;
using Avalonia.Data;
using Avalonia.Data.Converters;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia.Threading;
using Avalonia.VisualTree;
using System.Globalization;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Appearance;
using Avalonia.Markup.Xaml.MarkupExtensions;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Extensions;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Windows;

namespace LiberaFx.Views.Controls;

public sealed class ParameterEditorHost : ContentControl
{
    public static readonly AttachedProperty<GridLength> LabelColumnWidthProperty =
        AvaloniaProperty.RegisterAttached<ParameterEditorHost, Control, GridLength>(
            "LabelColumnWidth", new GridLength(124), inherits: true);

    public bool WrapVectorComponents { get; set; }
    public bool Compact { get; set; }

    private readonly List<RadioButton> _booleanOptions = [];
    private TextBlock? _missingEditorMessage;
    private InspectorEditorHost? _pluginEditor;

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        DisposePluginEditor();
        Content = null;
        if (this.IsAttachedToVisualTree()) BuildParameterEditor();
    }

    private void BuildParameterEditor()
    {
        _booleanOptions.Clear();
        _missingEditorMessage = null;
        if (DataContext is not NodeParameterEditorViewModel parameter)
        {
            Content = null;
            return;
        }
        var editorKind = parameter.Editor?.Kind;
        var pluginService = InspectorPluginService.Shared;
        var custom = editorKind is null
            ? pluginService.HasConfiguredDefault(parameter.Type)
                ? pluginService.CreateDefaultEditor(parameter.Type, parameter)
                : InspectorEditors.CreateEditor(parameter)
            : editorKind.StartsWith("inspector:", StringComparison.Ordinal)
                ? pluginService.CreateNamedEditor(editorKind["inspector:".Length..], parameter.Type, parameter)
                : InspectorEditors.CreateNamedEditor(parameter, editorKind);
        _pluginEditor = custom as InspectorEditorHost;
        var editor = custom ?? (parameter.CreateEmitShapeEditor() is { } emit ? emit : parameter.CreateTextCardEditor() is { } card ? card : editorKind == "choices" ? CreateChoiceEditor(parameter) :
            editorKind == "pictures" ? LiberaFx.Views.Procedural.NoiseCardTools.KindEditor(parameter) :
            editorKind == "font" ? CreateFontEditor(parameter) :
            editorKind == "slider" ? CreateSlider(parameter) : CreateStandard(parameter));
        editor.Bind(IsEnabledProperty, new Binding(nameof(parameter.CanEditValue)));
        editor.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.Name)));
        var status = new TextBlock { Name = "ParameterStatus", TextWrapping = TextWrapping.Wrap };
        status.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectErrorBrush"));
        status.Bind(TextBlock.TextProperty, new Binding(nameof(parameter.Status)));
        status.Bind(IsVisibleProperty, new Binding(nameof(parameter.Status)) { Converter = StringConverters.IsNotNullOrEmpty });
        if (Compact)
        {
            Content = new StackPanel { Spacing = 2, Children = { editor, status } };
            RefreshLocalizedLabels(editorKind);
            return;
        }
        _missingEditorMessage = new TextBlock
        {
            IsVisible = custom is null && (editorKind?.StartsWith("inspector:", StringComparison.Ordinal) == true ||
                editorKind is not (null or "slider" or "text" or "radio" or "multiline" or "choices" or "pictures" or "font")),
            TextWrapping = TextWrapping.Wrap
        };
        _missingEditorMessage.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectErrorBrush"));
        var missing = _missingEditorMessage;
        missing.IsVisible = custom is null && (editorKind?.StartsWith("inspector:", StringComparison.Ordinal) == true ||
            editorKind is not (null or "slider" or "text" or "radio" or "multiline" or "choices" or "pictures" or "font"));
        var label = new TextBlock { FontWeight = FontWeight.Normal };
        label.Bind(TextBlock.TextProperty, new Binding(nameof(parameter.Name)));
        label.TextWrapping = TextWrapping.Wrap;
        label.VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center;
        label.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.Description)));
        if (parameter.Type is "float" or "int" && editor is TextBox scalar)
            NumberDrag.AttachLabel(label, scalar);
        var disconnect = CreateActionButton("DisconnectParameterButton", EditorIcon.Disconnect);
        disconnect.Bind(IconButton.IconProperty, new Binding(nameof(parameter.ConnectionIcon)));
        disconnect.Bind(Button.CommandProperty, new Binding(nameof(parameter.DisconnectCommand)));
        disconnect.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.ConnectionHint)));
        disconnect.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.ConnectionHint)));
        var lockButton = CreateActionButton("LockParameterButton", EditorIcon.Unlock);
        lockButton.Bind(IconButton.IconProperty, new Binding(nameof(parameter.LockIcon)));
        lockButton.Bind(Button.CommandProperty, new Binding(nameof(parameter.ToggleLockCommand)));
        lockButton.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.LockHint)));
        lockButton.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.LockHint)));
        var reset = CreateActionButton("ResetParameterButton", EditorIcon.Reset);
        reset.Bind(Button.CommandProperty, new Binding(nameof(parameter.ResetCommand)));
        reset.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.ResetHint)));
        reset.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.ResetHint)));
        var publish = CreateActionButton("PublishGroupParameterButton", EditorIcon.Pin);
        publish.Bind(Button.CommandProperty, new Binding(nameof(parameter.PublishCommand)));
        publish.Bind(IsVisibleProperty, new Binding(nameof(parameter.ShowPublish)));
        publish.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.PublishHint)));
        publish.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.PublishHint)));
        // #114: the pin of an exposed value is drawn in the selection colour, as in the stack.
        publish.Bind(ForegroundProperty, new MultiBinding
        {
            Bindings =
            {
                new Binding(nameof(parameter.IsPinExposed)), publish.GetResourceObservable("EffectSelectionBorderBrush").ToBinding(),
                publish.GetResourceObservable("EffectMutedForegroundBrush").ToBinding()
            },
            Converter = new Avalonia.Data.Converters.FuncMultiValueConverter<object?, object?>(values =>
                values.ToArray() is [bool exposed, var on, var off] ? exposed ? on : off : null)
        });
        var browseResource = CreateActionButton("BrowseResourceParameterButton", EditorIcon.Open);
        browseResource.Bind(IsVisibleProperty, new Binding(nameof(parameter.IsResourceParameter)));
        browseResource.Bind(IsEnabledProperty, new Binding(nameof(parameter.CanEditValue)));
        browseResource.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.BrowseResourceHint)));
        browseResource.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.BrowseResourceHint)));
        browseResource.Click += (_, _) => parameter.OpenResourceBrowser();
        var revealResource = CreateActionButton("RevealResourceParameterButton", EditorIcon.Frame);
        revealResource.Bind(IsVisibleProperty, new Binding(nameof(parameter.IsResourceParameter)));
        revealResource.Bind(IsEnabledProperty, new Binding(nameof(parameter.CanRevealResource)));
        revealResource.Bind(ToolTip.TipProperty, new Binding(nameof(parameter.RevealResourceHint)));
        revealResource.Bind(AutomationProperties.NameProperty, new Binding(nameof(parameter.RevealResourceHint)));
        revealResource.Click += (_, _) => parameter.RevealResource();
        var actions = new StackPanel
        {
            Orientation = Avalonia.Layout.Orientation.Horizontal,
            Spacing = 2,
            VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center,
            Children = { browseResource, revealResource, publish, disconnect, lockButton, reset }
        };
        var row = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("124,*,Auto"),
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto,Auto"),
            ColumnSpacing = 14,
            RowSpacing = 2,
            MinHeight = InputSize.Height,
            Children = { label, editor, actions, status, missing }
        };
        // #97: the asset each target engine has for a resource parameter, with Pick per engine.
        var engineAssets = new ItemsControl
        {
            Name = "EngineAssetRows",
            ItemsSource = parameter.EngineAssets,
            ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<EngineAssetRow>((item, _) => CreateEngineAssetRow(item), true)
        };
        engineAssets.Bind(IsVisibleProperty, new Binding(nameof(parameter.HasEngineAssets)));
        Grid.SetColumn(engineAssets, 1);
        Grid.SetColumnSpan(engineAssets, 2);
        Grid.SetRow(engineAssets, 3);
        row.Children.Add(engineAssets);
        // #117: a missing asset keeps its path; Reassign (this place) or Reassign All (every use of the path).
        var missingAsset = CreateMissingAssetRow(parameter);
        row.RowDefinitions.Add(new RowDefinition(GridLength.Auto));
        Grid.SetColumn(missingAsset, 1);
        Grid.SetColumnSpan(missingAsset, 2);
        Grid.SetRow(missingAsset, 4);
        row.Children.Add(missingAsset);
        row.ColumnDefinitions[0].Bind(ColumnDefinition.WidthProperty, this.GetObservable(LabelColumnWidthProperty));
        Grid.SetColumn(editor, 1);
        Grid.SetColumn(actions, 2);
        Grid.SetColumn(status, 1);
        Grid.SetRow(status, 1);
        Grid.SetColumn(missing, 1);
        Grid.SetRow(missing, 2);
        Content = row;
        RefreshLocalizedLabels(editorKind);
    }

    private static Control CreateMissingAssetRow(NodeParameterEditorViewModel parameter)
    {
        var text = new TextBlock
        {
            Name = "MissingAssetText", TextWrapping = TextWrapping.Wrap,
            VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center
        };
        text.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectErrorBrush"));
        text.Bind(TextBlock.TextProperty, new Binding(nameof(parameter.MissingAssetText)));
        Button Action(string name, string key, string hint, Action click)
        {
            var button = new Button { Name = name, Padding = new Thickness(6, 1) };
            button.Bind(Button.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
            button.Content = LocalizationService.Shared.Get(key);
            button.Bind(IsEnabledProperty, new Binding(nameof(parameter.CanEditValue)));
            button.Bind(ToolTip.TipProperty, new Binding(hint));
            button.Bind(AutomationProperties.NameProperty, new Binding(hint));
            button.Click += (_, _) => click();
            return button;
        }
        var reassign = Action("ReassignMissingAssetButton", "Editor.MissingAsset.Reassign",
            nameof(parameter.ReassignHint), parameter.ReassignMissingAsset);
        var reassignAll = Action("ReassignAllMissingAssetButton", "Editor.MissingAsset.ReassignAll",
            nameof(parameter.ReassignAllHint), parameter.ReassignAllMissingAsset);
        var panel = new WrapPanel { Name = "MissingAssetRow", Children = { text, reassign, reassignAll } };
        reassign.Margin = reassignAll.Margin = new Thickness(6, 2, 0, 2);
        panel.Bind(IsVisibleProperty, new Binding(nameof(parameter.IsMissingAsset)));
        return panel;
    }

    private static Control CreateEngineAssetRow(EngineAssetRow? item)
    {
        if (item is null) return new Panel();
        var engine = new TextBlock { Text = item.Engine, Width = 64, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
        var value = new TextBlock
        {
            Text = item.ValueText, TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center
        };
        ToolTip.SetTip(value, item.ValueText);
        if (item.Value is null) value.Bind(ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        var state = new TextBlock { Text = item.StateText, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
        state.Bind(TextBlock.FontSizeProperty, new DynamicResourceExtension("EditorSmallFontSize"));
        state.Bind(ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        var pick = CreateActionButton("PickEngineAssetButton", EditorIcon.Open);
        pick.Command = item.PickCommand;
        pick.IsEnabled = item.CanPick;
        ToolTip.SetTip(pick, item.PickHint);
        AutomationProperties.SetName(pick, item.PickHint);
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto,Auto"), ColumnSpacing = 8, Children = { engine, value, state, pick } };
        Grid.SetColumn(value, 1);
        Grid.SetColumn(state, 2);
        Grid.SetColumn(pick, 3);
        return grid;
    }

    internal static IconButton CreateActionButton(string name, EditorIcon icon)
    {
        var button = new IconButton
        {
            Name = name, Icon = icon,
            Width = InputSize.Height, Height = InputSize.Height, MinWidth = InputSize.Height, MinHeight = InputSize.Height, // beside an input
            Padding = new Thickness(3),
            Background = Brushes.Transparent,
            BorderThickness = new Thickness(0)
        };
        button.Bind(ForegroundProperty, new DynamicResourceExtension("EffectMutedForegroundBrush"));
        if (button.Content is Avalonia.Controls.Shapes.Shape glyph)
        {
            glyph.Stretch = Stretch.Uniform; // without it the picture of 18 keeps its size and is not in the middle
            glyph.Width = 14;
            glyph.Height = 14;
        }
        return button;
    }

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        if (Content is null) BuildParameterEditor();
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        RefreshLocalizedLabels(DataContext is NodeParameterEditorViewModel parameter ? parameter.Editor?.Kind : null);
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;
        DisposePluginEditor();
        Content = null;
        base.OnDetachedFromVisualTree(e);
    }

    private void DisposePluginEditor()
    {
        _pluginEditor?.Dispose();
        _pluginEditor = null;
    }

    private void OnLanguageChanged(object? sender, EventArgs e) =>
        RefreshLocalizedLabels(DataContext is NodeParameterEditorViewModel parameter ? parameter.Editor?.Kind : null);

    private void RefreshLocalizedLabels(string? editorKind)
    {
        if (_missingEditorMessage is not null && DataContext is NodeParameterEditorViewModel parameter)
            _missingEditorMessage.Text = LocalizationService.Shared.Get("Panels.MissingInspector", editorKind);
        if (_booleanOptions.Count == 2)
        {
            _booleanOptions[0].Content = LocalizationService.Shared.Get("Panels.True");
            _booleanOptions[1].Content = LocalizationService.Shared.Get("Panels.False");
        }
    }

    private Control CreateStandard(NodeParameterEditorViewModel parameter)
    {
        if (parameter.Type == "bool")
        {
            if (parameter.Editor?.Kind == "radio") return CreateBooleanRadio(parameter);
            var check = new CheckBox();
            check.Bind(ToggleButton.IsCheckedProperty, new Binding(nameof(parameter.BoolValue)) { Mode = BindingMode.TwoWay });
            return check;
        }
        if (GraphEnumDefinition.TryGetTypeId(parameter.Type, out _))
            return CreateEnumEditor(parameter);
        if (parameter.Type is "vector2" or "vector3" or "vector4")
        {
            var count = parameter.Type == "vector2" ? 2 : parameter.Type == "vector3" ? 3 : 4;
            Panel panel = WrapVectorComponents
                ? new VectorComponentPanel()
                : new Grid { ColumnDefinitions = new ColumnDefinitions(string.Join(",", Enumerable.Repeat("*", count))), ColumnSpacing = 4 };
            var index = 0;
            foreach (var component in new[] { "X", "Y", "Z", "W" }.Take(count))
            {
                var box = CreateTextBox(component);
                if (WrapVectorComponents)
                {
                    AutomationProperties.SetName(box, component);
                    box.Bind(ToolTip.TipProperty, new Binding(component));
                }
                var accentColor = component switch
                {
                    "X" => Color.Parse("#e05252"),
                    "Y" => Color.Parse("#5bb85b"),
                    "Z" => Color.Parse("#4b8df8"),
                    _ => Color.Parse("#9a9a9a")
                };
                var bar = new Border
                {
                    Width = 2,
                    CornerRadius = new CornerRadius(1),
                    Margin = new Thickness(0, 2),
                    Background = new SolidColorBrush(accentColor)
                };
                var label = new TextBlock { Text = component, VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center };
                if (WrapVectorComponents)
                {
                    label.Width = 14;
                }
                EnableDrag(box, parameter, component);
                NumberDrag.AttachLabel(label, box);
                Control editorControl = Compact ? WrapEllipsisDisplay(box, component) : box;
                var cell = new Grid
                {
                    ColumnDefinitions = new ColumnDefinitions("Auto,Auto,*"),
                    ColumnSpacing = 3,
                    Children = { bar, label, editorControl }
                };
                Grid.SetColumn(label, 1);
                Grid.SetColumn(editorControl, 2);
                if (panel is Grid)
                {
                    Grid.SetColumn(cell, index++);
                }
                panel.Children.Add(cell);
            }
            return panel;
        }
        if (parameter.Type == ColorKeysParameter.Type && parameter.PictureOperation is { } picture)
        {
            var ramp = new Procedural.PictureNodeEditor(picture, parameter.EditPicture);
            parameter.PropertyChanged += (_, e) =>
            {
                if (e.PropertyName is null or "" or nameof(parameter.JsonValue) && parameter.PictureOperation is { } now) ramp.Show(now);
            };
            return ramp;
        }
        if (parameter.Type == CurveParameter.Type)
        {
            var curve = new CurveKeysEditor(CurveParameter.Parse(parameter.InspectorValue));
            curve.Committed += edited => parameter.TrySetInspectorValue(edited.ToJson());
            parameter.PropertyChanged += (_, e) =>
            {
                if (e.PropertyName is null or "" or nameof(parameter.JsonValue) or nameof(parameter.ValueText)) curve.Curve = CurveParameter.Parse(parameter.InspectorValue);
            };
            return curve;
        }
        if (parameter.Type == LineStripsParameter.Type)
        {
            var strips = new ViewModels.Procedural.LineStripsViewModel(LineStripsParameter.Parse(parameter.InspectorValue));
            strips.Committed += edited => parameter.TrySetInspectorValue(LineStripsParameter.ToJson(edited));
            parameter.PropertyChanged += (_, e) =>
            {
                if (e.PropertyName is null or "" or nameof(parameter.JsonValue) or nameof(parameter.ValueText)) strips.Strips = LineStripsParameter.Parse(parameter.InspectorValue);
            };
            return new Procedural.LineStripsView(strips);
        }
        if (parameter.Type == "color")
        {
            var button = new Button { HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch };
            void RefreshButton()
            {
                var color = parameter.ColorValue;
                button.Content = new StackPanel
                {
                    Orientation = Avalonia.Layout.Orientation.Horizontal,
                    Spacing = 8,
                    Children =
                    {
                        new Border { Width = 24, Height = 18, Child = new ColorSwatch { Color = color },
                            BorderBrush = Brushes.Gray, BorderThickness = new Thickness(1) },
                        new TextBlock { Text = parameter.ColorComponents.Intensity > 1
                            ? $"HDR {parameter.DisplayValue}" : color.ToString(), TextTrimming = TextTrimming.CharacterEllipsis }
                    }
                };
            }
            RefreshButton();
            parameter.PropertyChanged += (_, e) =>
            {
                if (e.PropertyName == nameof(parameter.ColorValue)) RefreshButton();
            };
            button.Click += async (_, _) =>
            {
                if (TopLevel.GetTopLevel(button) is not Window owner) return;
                var dialog = new ColorEditorWindow(parameter.ColorComponents);
                var selected = await dialog.ShowDialog<RgbaColor?>(owner);
                if (selected is { } color) parameter.SetColor(color);
            };
            return button;
        }
        var text = CreateTextBox(nameof(parameter.ValueText));
        text.IsReadOnly = parameter.IsMaterialSlot;
        if (parameter.Type is "float" or "int") EnableDrag(text, parameter, nameof(parameter.ValueText));
        if (parameter.Editor?.Kind == "multiline")
        {
            text.AcceptsReturn = true;
            text.TextWrapping = TextWrapping.Wrap;
            text.MinHeight = 100;
            text.MaxHeight = 280;
            return text;
        }
        if (parameter.NameOffers.Count != 0) return WithOffers(text, parameter);
        return Compact && parameter.Type is "float" or "int"
            ? WrapEllipsisDisplay(text, nameof(parameter.ValueText))
            : text;
    }

    // A name can be typed, or taken from a list.
    private static Control WithOffers(TextBox text, NodeParameterEditorViewModel parameter)
    {
        var button = new Button { Name = "NameOffers", Content = "▾", Padding = new Thickness(6, 2), Margin = new Thickness(4, 0, 0, 0) };
        ToolTip.SetTip(button, LocalizationService.Shared.Get("PostProcess.Group"));
        AutomationProperties.SetName(button, LocalizationService.Shared.Get("PostProcess.Group"));
        button.Click += (_, _) =>
        {
            var menu = new MenuFlyout();
            foreach (var offer in parameter.NameOffers)
            {
                var item = new MenuItem { Header = offer.Name };
                item.Click += (_, _) => parameter.ValueText = offer.Value;
                menu.Items.Add(item);
            }
            menu.ShowAt(button);
        };
        Grid.SetColumn(button, 1);
        return new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), Children = { text, button } };
    }

    // An installed font (each shown in its own face), or the first entry: empty, the default.
    private static Control CreateFontEditor(NodeParameterEditorViewModel parameter)
    {
        var names = new List<string> { "" };
        names.AddRange(LiberaFx.Services.Settings.ThemeSettingsService.InstalledFontFamilies());
        var current = parameter.ValueText ?? "";
        if (!names.Contains(current, StringComparer.OrdinalIgnoreCase)) names.Add(current);
        var combo = new ComboBox
        {
            ItemsSource = names, HorizontalAlignment = Avalonia.Layout.HorizontalAlignment.Stretch, MaxDropDownHeight = 360,
            ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<string>((name, _) => new FontNameText { FontName = name })
        };
        var syncing = false;
        void Refresh()
        {
            syncing = true;
            combo.SelectedItem = names.FirstOrDefault(name => string.Equals(name, parameter.ValueText ?? "", StringComparison.OrdinalIgnoreCase));
            syncing = false;
        }
        Refresh();
        combo.SelectionChanged += (_, _) =>
        {
            if (!syncing && combo.SelectedItem is string name && name != (parameter.ValueText ?? "")) parameter.ValueText = name;
        };
        parameter.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(parameter.ValueText)) Refresh(); };
        return combo;
    }

    private Control CreateBooleanRadio(NodeParameterEditorViewModel parameter)
    {
        var group = Guid.NewGuid().ToString();
        var on = new RadioButton { GroupName = group };
        var off = new RadioButton { GroupName = group };
        _booleanOptions.Add(on);
        _booleanOptions.Add(off);
        var syncing = false;
        void Refresh()
        {
            syncing = true;
            on.IsChecked = parameter.BoolValue;
            off.IsChecked = !parameter.BoolValue;
            syncing = false;
        }
        Refresh();
        on.IsCheckedChanged += (_, _) => { if (!syncing && on.IsChecked == true) parameter.BoolValue = true; };
        off.IsCheckedChanged += (_, _) => { if (!syncing && off.IsChecked == true) parameter.BoolValue = false; };
        parameter.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(parameter.BoolValue)) Refresh(); };
        return new StackPanel { Orientation = Avalonia.Layout.Orientation.Horizontal, Spacing = 12, Children = { on, off } };
    }

    private static Control CreateEnumEditor(NodeParameterEditorViewModel parameter)
    {
        var combo = new ComboBox { DisplayMemberBinding = new Binding(nameof(GraphEnumValue.Name)) };
        var syncing = false;
        void Refresh()
        {
            syncing = true;
            var values = parameter.EnumValues;
            combo.ItemsSource = values;
            combo.SelectedItem = values.FirstOrDefault(item => item.Value == parameter.EnumValue);
            syncing = false;
        }
        Refresh();
        combo.SelectionChanged += (_, _) =>
        {
            if (!syncing && combo.SelectedItem is GraphEnumValue value) parameter.EnumValue = value.Value;
        };
        parameter.PropertyChanged += (_, e) => { if (e.PropertyName == nameof(parameter.EnumValue)) Refresh(); };
        return combo;
    }

    private static Control CreateChoiceEditor(NodeParameterEditorViewModel parameter)
    {
        var combo = new ComboBox { DisplayMemberBinding = new Binding(nameof(NodeParameterChoice.Name)) };
        var syncing = false;
        void Refresh()
        {
            syncing = true;
            var values = parameter.StringChoices;
            combo.ItemsSource = values;
            combo.SelectedItem = values.FirstOrDefault(choice => choice.Value == parameter.StringChoice);
            syncing = false;
        }
        Refresh();
        combo.SelectionChanged += (_, _) =>
        {
            if (!syncing && combo.SelectedItem is NodeParameterChoice choice) parameter.StringChoice = choice.Value;
        };
        parameter.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName is nameof(parameter.StringChoice) or nameof(parameter.StringChoices)) Refresh();
        };
        return combo;
    }

    private static Control CreateSlider(NodeParameterEditorViewModel parameter)
    {
        var options = parameter.Editor!;
        var box = CreateTextBox(nameof(parameter.ValueText));
        EnableDrag(box, parameter, nameof(parameter.ValueText));
        var slider = new Slider
        {
            Minimum = options.Minimum!.Value,
            Maximum = options.Maximum!.Value,
            TickFrequency = options.Step ?? (parameter.Type == "int" ? 1 : (options.Maximum.Value - options.Minimum.Value) / 100),
            IsSnapToTickEnabled = options.Step.HasValue || parameter.Type == "int"
        };
        var syncing = false;
        var dragging = false;
        var changed = false;
        void RefreshSlider()
        {
            syncing = true;
            slider.Value = Math.Clamp(parameter.NumericValue, slider.Minimum, slider.Maximum);
            syncing = false;
        }
        RefreshSlider();
        parameter.PropertyChanged += (_, e) =>
        {
            if (e.PropertyName == nameof(parameter.NumericValue)) RefreshSlider();
        };
        slider.ValueChanged += (_, _) =>
        {
            if (syncing) return;
            if (dragging)
            {
                changed = true;
                box.SetCurrentValue(TextBox.TextProperty, slider.Value.ToString("G15", CultureInfo.CurrentCulture));
            }
            else parameter.NumericValue = slider.Value;
        };
        slider.AddHandler(InputElement.PointerPressedEvent, (_, e) =>
        {
            if (!e.GetCurrentPoint(slider).Properties.IsLeftButtonPressed) return;
            dragging = true;
            changed = false;
        }, RoutingStrategies.Tunnel);
        slider.AddHandler(InputElement.PointerReleasedEvent, (_, e) =>
        {
            if (!dragging || e.InitialPressMouseButton != MouseButton.Left) return;
            dragging = false;
            if (changed) parameter.NumericValue = slider.Value;
        }, RoutingStrategies.Bubble, handledEventsToo: true);
        slider.PointerCaptureLost += (_, _) => Dispatcher.UIThread.Post(() =>
        {
            if (!dragging) return;
            dragging = false;
            parameter.Refresh();
        });
        var panel = new Grid { ColumnDefinitions = new ColumnDefinitions("80,*"), ColumnSpacing = 8, Children = { box, slider } };
        Grid.SetColumn(slider, 1);
        return panel;
    }

    private static void EnableDrag(TextBox box, NodeParameterEditorViewModel parameter, string property)
    {
        if (parameter.Editor?.Minimum is { } minimum) NumberDrag.SetMinimum(box, minimum);
        if (parameter.Editor?.Maximum is { } maximum) NumberDrag.SetMaximum(box, maximum);
        if (parameter.Type == "int")
        {
            NumberDrag.SetMinimum(box, Math.Max(NumberDrag.GetMinimum(box), int.MinValue));
            NumberDrag.SetMaximum(box, Math.Min(NumberDrag.GetMaximum(box), int.MaxValue));
        }
        if (parameter.Editor?.Step is { } step) NumberDrag.SetStep(box, step);
        NumberDrag.SetLive(box, text => parameter.ShowLive(property, text));
        NumberDrag.SetKind(box, parameter.Type == "int" ? NumberKind.Whole : NumberKind.Real);
    }

    private static TextBox CreateTextBox(string property)
    {
        var box = new TextBox
        {
            MinWidth = 0,
            CornerRadius = new CornerRadius(2)
        };
        box.Resources["TextControlThemeMinWidth"] = 0.0;
        box.Bind(TextBox.TextProperty, new Binding(property)
        {
            Mode = BindingMode.TwoWay,
            UpdateSourceTrigger = UpdateSourceTrigger.LostFocus
        });
        return box;
    }

    // On compact node editors, show a '...' truncated TextBlock while unfocused and reveal the full TextBox on focus;
    // users can inspect/resize the Inspector panel for full precision.
    private static Control WrapEllipsisDisplay(TextBox box, string property)
    {
        var display = new TextBlock
        {
            TextTrimming = TextTrimming.CharacterEllipsis,
            VerticalAlignment = Avalonia.Layout.VerticalAlignment.Center,
            IsHitTestVisible = false
        };
        // Where the box has its text: inside the border and the padding.
        display.Bind(MarginProperty, new Binding(nameof(box.Padding)) { Source = box, Converter = new FuncValueConverter<Thickness, Thickness>(padding => padding + new Thickness(1)) });
        display.Bind(TextBlock.TextProperty, box.GetObservable(TextBox.TextProperty).ToBinding()); // follows a drag on the box too
        display.Bind(TextBlock.ForegroundProperty, new DynamicResourceExtension("EffectForegroundBrush"));
        box.Foreground = Brushes.Transparent;
        box.CaretBrush = Brushes.Transparent;
        box.Bind(ToolTip.TipProperty, new Binding(property));
        box.GotFocus += (_, _) =>
        {
            display.IsVisible = false;
            box.ClearValue(TextBox.ForegroundProperty);
            box.ClearValue(TextBox.CaretBrushProperty);
        };
        box.LostFocus += (_, _) =>
        {
            display.IsVisible = true;
            box.Foreground = Brushes.Transparent;
            box.CaretBrush = Brushes.Transparent;
        };
        return new Grid { Children = { box, display } };
    }
}
