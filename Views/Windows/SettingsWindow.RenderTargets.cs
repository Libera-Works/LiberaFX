using System.Globalization;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Windows;

// Settings ▸ Project ▸ Render Targets (docs/design/post-process.md §1.3): the active project's render target slots as a plain
// list editor. Each row edits one slot; Save validates the whole list (at most 8, unique names) and stores it on the
// team project. The Target cards and the compiler read the active project's list.
public partial class SettingsWindow
{
    private readonly List<RenderTargetSlotRow> _renderTargetRows = [];

    private void LoadRenderTargets(TeamProfile profile) => ShowRenderTargets(profile.Name, profile.EffectiveRenderTargetSlots);

    private void ShowRenderTargets(string projectName, IReadOnlyList<RenderTargetSlot> slots)
    {
        var text = LocalizationService.Shared;
        RenderTargetsProject.Text = text.Get("RenderTarget.Settings.Project", projectName);
        _renderTargetRows.Clear();
        RenderTargetRows.Children.Clear();
        foreach (var slot in slots) AddRenderTargetRow(slot);
        AddRenderTargetButton.IsEnabled = _renderTargetRows.Count < RenderTargets.MaximumSlots;
    }

    private void AddRenderTargetRow(RenderTargetSlot slot)
    {
        var row = new RenderTargetSlotRow(slot, OnRemoveRenderTargetRow);
        _renderTargetRows.Add(row);
        RenderTargetRows.Children.Add(row.View);
        AddRenderTargetButton.IsEnabled = _renderTargetRows.Count < RenderTargets.MaximumSlots;
    }

    private void OnRemoveRenderTargetRow(RenderTargetSlotRow row)
    {
        _renderTargetRows.Remove(row);
        RenderTargetRows.Children.Remove(row.View);
        AddRenderTargetButton.IsEnabled = _renderTargetRows.Count < RenderTargets.MaximumSlots;
    }

    private void OnAddRenderTargetClick(object? sender, RoutedEventArgs e)
    {
        if (_renderTargetRows.Count >= RenderTargets.MaximumSlots) return;
        var names = _renderTargetRows.Select(row => row.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var name = "Target";
        for (var suffix = 2; names.Contains(name); ++suffix) name = "Target" + suffix;
        AddRenderTargetRow(new RenderTargetSlot(name,
            [new(), new(), new(), new()], RenderTargetSlot.BlendAdd, [0, 0, 0, 0], true, null));
    }

    private void OnDefaultRenderTargetsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is MainViewModel model) ShowRenderTargets(model.TeamProfiles.Active.Name, RenderTargets.DefaultSlots);
    }

    private void OnSaveRenderTargetsClick(object? sender, RoutedEventArgs e)
    {
        if (DataContext is not MainViewModel model) return;
        // A clear value that does not parse reaches the validation as NaN, which names the slot in the status.
        var slots = _renderTargetRows.Select(row => row.Read()).ToArray();
        if (model.TeamProfiles.SaveRenderTargets(model.TeamProfiles.Active.Id, slots))
            LoadRenderTargets(model.TeamProfiles.Active);
    }

    /// <summary>One slot's editors: name, blend, depth test, consumer, clear RGBA and the four channels.</summary>
    private sealed class RenderTargetSlotRow
    {
        private readonly TextBox _name = new() { Width = FieldWidth };
        private readonly ComboBox _blend = Choice("RenderTarget.Blend.", RenderTargetSlot.Blends);
        private readonly CheckBox _depthTest = new();
        private readonly ComboBox _consumer = Choice("RenderTarget.Consumer.", [NoConsumer, .. RenderTargets.Consumers]);
        private readonly TextBox _clear = new() { Width = FieldWidth };
        private readonly ComboBox _clearMode = Choice("RenderTarget.ClearMode.", RenderTargetSlot.ClearModes);
        private readonly TextBox[] _labels = new TextBox[4];
        private readonly CheckBox[] _signed = new CheckBox[4];
        private const double FieldWidth = 220;
        private const string NoConsumer = "None";

        public Border View { get; }
        public string Name => _name.Text?.Trim() ?? "";

        public RenderTargetSlotRow(RenderTargetSlot slot, Action<RenderTargetSlotRow> remove)
        {
            _name.Text = slot.Name;
            _blend.SelectedItem = slot.Blend;
            _depthTest.IsChecked = slot.DepthTest;
            _consumer.SelectedItem = string.IsNullOrEmpty(slot.Consumer) ? NoConsumer : slot.Consumer;
            _clear.Text = string.Join(", ", slot.Clear.Select(value => value.ToString(CultureInfo.InvariantCulture)));
            _clearMode.SelectedItem = slot.ClearMode;
            // A label is always in front of its field, or above its column, and every slot has the same columns.
            var settings = new Grid { ColumnDefinitions = new("110,Auto"), ColumnSpacing = 8, RowSpacing = 4, Margin = new Avalonia.Thickness(0, 0, 20, 8) };
            foreach (var (key, field) in new (string, Control)[]
                     {
                         ("Name", _name), ("Blend", _blend), ("DepthTest", _depthTest), ("Consumer", _consumer), ("Clear", _clear), ("ClearMode", _clearMode)
                     })
            {
                var row = settings.RowDefinitions.Count;
                settings.RowDefinitions.Add(new(GridLength.Auto));
                Put(settings, Label(key), row, 0);
                Localize(field, Avalonia.Automation.AutomationProperties.NameProperty, key);
                Put(settings, field, row, 1);
            }
            var channels = new Grid { ColumnDefinitions = new("Auto,Auto,Auto"), RowDefinitions = new("Auto,Auto,Auto,Auto,Auto,Auto"), ColumnSpacing = 8, RowSpacing = 4 };
            Put(channels, Label("ChannelLabel"), 0, 1);
            Put(channels, Label("Signed"), 0, 2);
            string[] names = ["R", "G", "B", "A"];
            for (var c = 0; c < 4; ++c)
            {
                _labels[c] = new TextBox { Width = 150, Text = slot.Channels.ElementAtOrDefault(c)?.Label ?? "" };
                _signed[c] = new CheckBox { MinWidth = 0, HorizontalAlignment = HorizontalAlignment.Center, IsChecked = slot.Channels.ElementAtOrDefault(c)?.Range == RenderTargetChannel.Signed };
                Avalonia.Automation.AutomationProperties.SetName(_labels[c], names[c]);
                Localize(_signed[c], Avalonia.Automation.AutomationProperties.NameProperty, "Signed");
                Put(channels, new TextBlock { Text = names[c] }, c + 1, 0);
                Put(channels, _labels[c], c + 1, 1);
                Put(channels, _signed[c], c + 1, 2);
            }
            var removeButton = new Button();
            Localize(removeButton, ContentControl.ContentProperty, "Remove");
            removeButton.Click += (_, _) => remove(this);
            Put(channels, removeButton, 5, 1);
            View = new Border
            {
                Padding = new Avalonia.Thickness(8), BorderThickness = new Avalonia.Thickness(1), CornerRadius = new Avalonia.CornerRadius(4),
                BorderBrush = Avalonia.Media.Brushes.Gray,
                // Side by side, or one under the other in a narrow window.
                Child = new WrapPanel { Children = { settings, channels } }
            };
        }

        // The items are the saved values; only what is shown is translated.
        private static ComboBox Choice(string names, IReadOnlyList<string> values) => new()
        {
            Width = FieldWidth, ItemsSource = values,
            ItemTemplate = new Avalonia.Controls.Templates.FuncDataTemplate<string>((value, _) => new LocalizedOptionText { KeyPrefix = names, Value = value })
        };

        // Follows a change of the language while the window is open, with what is typed left alone.
        private static void Localize(Control control, Avalonia.AvaloniaProperty property, string key) =>
            SettingsWindow.Localize(control, property, "RenderTarget.Settings." + key);

        private static TextBlock Label(string key)
        {
            var label = new TextBlock { Classes = { "editor-label" } };
            Localize(label, TextBlock.TextProperty, key);
            return label;
        }

        private static void Put(Grid grid, Control control, int row, int column)
        {
            control.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetRow(control, row);
            Grid.SetColumn(control, column);
            grid.Children.Add(control);
        }

        public RenderTargetSlot Read()
        {
            var clear = (_clear.Text ?? "").Split(',', StringSplitOptions.TrimEntries);
            var values = new double[4];
            if (clear.Length != 4 || !clear.Select((item, index) =>
                    double.TryParse(item, NumberStyles.Float, CultureInfo.InvariantCulture, out values[index])).All(parsed => parsed))
                values = [double.NaN, double.NaN, double.NaN, double.NaN];
            var consumer = _consumer.SelectedItem as string;
            return new RenderTargetSlot(Name,
                Enumerable.Range(0, 4).Select(c => new RenderTargetChannel(_labels[c].Text?.Trim() ?? "",
                    _signed[c].IsChecked == true ? RenderTargetChannel.Signed : RenderTargetChannel.Unit)).ToArray(),
                _blend.SelectedItem as string ?? RenderTargetSlot.BlendAdd, values, _depthTest.IsChecked == true,
                consumer is not null && RenderTargets.Consumers.Contains(consumer) ? consumer : null,
                _clearMode.SelectedItem as string ?? RenderTargetSlot.ClearEveryFrame);
        }
    }
}
