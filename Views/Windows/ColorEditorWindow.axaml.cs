using Avalonia.Controls;
using Avalonia.Automation;
using Avalonia.Interactivity;
using Avalonia.Media;
using Avalonia;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Controls;
using LiberaFx.Models.Graph;
using System.Globalization;

namespace LiberaFx.Views.Windows;

public partial class ColorEditorWindow : Window
{
    private readonly ColorPaletteService _palette = new();
    private readonly List<MenuItem> _favoriteMenuItems = [];
    private RgbaColor _color = new(1, 1, 1, 1);

    public ColorEditorWindow()
    {
        InitializeComponent();
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        Closed += OnClosed;
        Picker.ColorChanged += (_, color) =>
        {
            _color = color;
            CurrentSwatch.Color = _color.Preview;
        };
        Picker.SetInitialColor(_color);
        CurrentSwatch.Color = _color.Preview;
        RefreshPalette();
    }

    public ColorEditorWindow(RgbaColor color) : this()
    {
        _color = color;
        Picker.SetInitialColor(_color);
        CurrentSwatch.Color = _color.Preview;
    }

    public ColorEditorWindow(Color color) : this(RgbaColor.FromColor(color)) { }

    private void OnAccept(object? sender, RoutedEventArgs e)
    {
        _color = Picker.SelectedColor;
        if (!_color.IsValid) return;
        _palette.AddRecent(_color);
        Close(_color);
    }
    private void OnCancel(object? sender, RoutedEventArgs e) => Close(null);

    private void OnLanguageChanged(object? sender, EventArgs e)
    {
        UpdatePaletteStatus();
        foreach (var item in _favoriteMenuItems)
            item.Header = LocalizationService.Shared.Get("Panels.RemoveFavorite");
    }

    private void OnClosed(object? sender, EventArgs e) =>
        LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;

    private void OnAddFavorite(object? sender, RoutedEventArgs e)
    {
        _color = Picker.SelectedColor;
        if (!_color.IsValid) return;
        CurrentSwatch.Color = _color.Preview;
        _palette.AddFavorite(_color);
        RefreshPalette();
    }

    private void UpdateControls()
    {
        Picker.SelectedColor = _color;
        CurrentSwatch.Color = _color.Preview;
    }

    private void RefreshPalette()
    {
        Populate(FavoritesPanel, _palette.Favorites, true);
        Populate(RecentPanel, _palette.Recent, false);
        UpdatePaletteStatus();
    }

    private void UpdatePaletteStatus()
    {
        const string loadFailure = "Could not load colors: ";
        const string saveFailure = "Could not save colors: ";
        var status = _palette.Status;
        PaletteStatus.Text = status switch
        {
            "Invalid color." => LocalizationService.Shared.Get("Panels.PaletteInvalidColor"),
            "Favorites are full." => LocalizationService.Shared.Get("Panels.PaletteFavoritesFull"),
            _ when status.StartsWith(loadFailure, StringComparison.Ordinal) =>
                LocalizationService.Shared.Get("Panels.PaletteLoadFailed", status[loadFailure.Length..]),
            _ when status.StartsWith(saveFailure, StringComparison.Ordinal) =>
                LocalizationService.Shared.Get("Panels.PaletteSaveFailed", status[saveFailure.Length..]),
            _ => status
        };
    }

    private void Populate(WrapPanel panel, IReadOnlyList<RgbaColor> colors, bool favorite)
    {
        panel.Children.Clear();
        if (favorite) _favoriteMenuItems.Clear();
        foreach (var color in colors)
        {
            var swatch = new Button
            {
                Width = 28, Height = 28, Padding = new Thickness(0), Margin = new Thickness(0, 0, 4, 4),
                Content = new ColorSwatch { Color = color.Preview },
                Background = Brushes.Transparent,
                BorderBrush = Brushes.Gray, BorderThickness = new Thickness(1)
            };
            var description = LocalizationService.Shared.Get(
                "Panels.ColorSwatch", color.R, color.G, color.B, color.A);
            ToolTip.SetTip(swatch, description);
            AutomationProperties.SetName(swatch, description);
            swatch.Click += (_, _) => { _color = color; UpdateControls(); };
            if (favorite)
            {
                var remove = new MenuItem
                {
                    Header = LocalizationService.Shared.Get("Panels.RemoveFavorite"),
                    Icon = new EditorIconView { Icon = LiberaFx.Models.Appearance.EditorIcon.Delete }
                };
                _favoriteMenuItems.Add(remove);
                remove.Click += (_, _) => { _palette.RemoveFavorite(color); RefreshPalette(); };
                swatch.ContextMenu = new ContextMenu { Items = { remove } };
            }
            panel.Children.Add(swatch);
        }
    }
}
