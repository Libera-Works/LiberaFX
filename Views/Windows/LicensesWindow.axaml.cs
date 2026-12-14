using Avalonia.Controls;
using Avalonia.Interactivity;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Windows;

/// <summary>About > Licenses: the third-party notices of this editor (#222).</summary>
public partial class LicensesWindow : Window
{
    public LicensesWindow() : this(null)
    {
    }

    public LicensesWindow(string? baseDirectory)
    {
        InitializeComponent();
        NoticesText.Text = ThirdPartyNotices.Load(baseDirectory)
            ?? LocalizationService.Shared.Get("Panels.LicensesMissing", ThirdPartyNotices.FileName);
    }

    private void OnCloseClick(object? sender, RoutedEventArgs e) => Close();
}
