using System.Reflection;
using Avalonia.Controls;
using Avalonia.Interactivity;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Windows;

public partial class AboutWindow : Window
{
    private readonly string? _version;

    public AboutWindow()
    {
        InitializeComponent();
        var assembly = typeof(App).Assembly;
        var version = assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()?.InformationalVersion
            ?? assembly.GetName().Version?.ToString();
        _version = version?.Split('+')[0] is { } plain && AppUpdateService.IsDevelopmentBuild(plain) ? null : version?.Split('+')[0];
        LocalizationService.Shared.LanguageChanged += OnLanguageChanged;
        Closed += OnClosed;
        UpdateVersion();
    }

    private void OnLanguageChanged(object? sender, EventArgs e) => UpdateVersion();

    private void UpdateVersion() => VersionText.Text = LocalizationService.Shared.Get(
        "Panels.Version", _version ?? AppUpdateService.GetDisplayVersion());

    private void OnClosed(object? sender, EventArgs e) =>
        LocalizationService.Shared.LanguageChanged -= OnLanguageChanged;

    private void OnCloseClick(object? sender, RoutedEventArgs e) => Close();

    // #222: third-party notices of this editor.
    private async void OnLicensesClick(object? sender, RoutedEventArgs e) => await new LicensesWindow().ShowDialog(this);
}
