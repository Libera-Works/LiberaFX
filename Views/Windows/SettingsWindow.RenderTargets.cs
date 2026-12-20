using System.Globalization;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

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
        private readonly TextBox _name = new() { Width = 160 };
        private readonly ComboBox _blend = new() { Width = 90, ItemsSource = RenderTargetSlot.Blends };
        private readonly CheckBox _depthTest = new();
        private readonly ComboBox _consumer = new() { MinWidth = 220 };
        private readonly TextBox _clear = new() { Width = 140 };
        private readonly ComboBox _clearMode = new() { Width = 120, ItemsSource = RenderTargetSlot.ClearModes };
        private readonly TextBox[] _labels = new TextBox[4];
        private readonly CheckBox[] _signed = new CheckBox[4];

        public Border View { get; }
        public string Name => _name.Text?.Trim() ?? "";

        public RenderTargetSlotRow(RenderTargetSlot slot, Action<RenderTargetSlotRow> remove)
        {
            var text = LocalizationService.Shared;
            _name.Text = slot.Name;
            Avalonia.Automation.AutomationProperties.SetName(_name, text.Get("RenderTarget.Settings.Name"));
            _blend.SelectedItem = slot.Blend;
            _depthTest.Content = text.Get("RenderTarget.Settings.DepthTest");
            _depthTest.IsChecked = slot.DepthTest;
            var none = text.Get("RenderTarget.Settings.NoConsumer");
            _consumer.ItemsSource = new[] { none }.Concat(RenderTargets.Consumers).ToArray();
            _consumer.SelectedItem = string.IsNullOrEmpty(slot.Consumer) ? none : slot.Consumer;
            _clear.Text = string.Join(", ", slot.Clear.Select(value => value.ToString(CultureInfo.InvariantCulture)));
            _clearMode.SelectedItem = slot.ClearMode;
            Avalonia.Automation.AutomationProperties.SetName(_clearMode, text.Get("RenderTarget.Settings.ClearMode"));
            var removeButton = new Button { Content = text.Get("RenderTarget.Settings.Remove") };
            removeButton.Click += (_, _) => remove(this);
            var header = new WrapPanel { Orientation = Orientation.Horizontal };
            foreach (var item in new Control[]
                     {
                         Label(text.Get("RenderTarget.Settings.Name")), _name, Label(text.Get("RenderTarget.Settings.Blend")), _blend,
                         _depthTest, Label(text.Get("RenderTarget.Settings.Consumer")), _consumer,
                         Label(text.Get("RenderTarget.Settings.Clear")), _clear,
                         Label(text.Get("RenderTarget.Settings.ClearMode")), _clearMode, removeButton
                     })
            {
                item.Margin = new Avalonia.Thickness(0, 0, 8, 4);
                item.VerticalAlignment = VerticalAlignment.Center;
                header.Children.Add(item);
            }
            var channels = new WrapPanel { Orientation = Orientation.Horizontal };
            string[] names = ["R", "G", "B", "A"];
            for (var c = 0; c < 4; ++c)
            {
                _labels[c] = new TextBox { Width = 120, Text = slot.Channels.ElementAtOrDefault(c)?.Label ?? "",
                    Watermark = text.Get("RenderTarget.Settings.ChannelLabel") };
                _signed[c] = new CheckBox { Content = text.Get("RenderTarget.Settings.Signed"),
                    IsChecked = slot.Channels.ElementAtOrDefault(c)?.Range == RenderTargetChannel.Signed };
                foreach (var item in new Control[] { Label(names[c]), _labels[c], _signed[c] })
                {
                    item.Margin = new Avalonia.Thickness(0, 0, 6, 4);
                    item.VerticalAlignment = VerticalAlignment.Center;
                    channels.Children.Add(item);
                }
            }
            View = new Border
            {
                Padding = new Avalonia.Thickness(8), BorderThickness = new Avalonia.Thickness(1), CornerRadius = new Avalonia.CornerRadius(4),
                BorderBrush = Avalonia.Media.Brushes.Gray,
                Child = new StackPanel { Spacing = 4, Children = { header, channels } }
            };
        }

        private static TextBlock Label(string value) => new() { Text = value };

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
