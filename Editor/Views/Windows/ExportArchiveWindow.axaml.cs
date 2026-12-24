using Avalonia.Controls;
using Avalonia.Interactivity;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Windows;

/// <summary>#466: asked before an archive is written: does the undo history go into it? Closes with the answer, or with null.</summary>
public partial class ExportArchiveWindow : Window
{
    public ExportArchiveWindow() : this(0) { }

    public ExportArchiveWindow(int steps)
    {
        InitializeComponent();
        var saved = UndoHistoryPreferences.EffectiveMaximumSavedEntries != UndoHistoryPreferences.SaveNone;
        HistoryBox.Content = LocalizationService.Shared.Get("Editor.ExportArchiveHistory", steps);
        HistoryBox.IsEnabled = saved;
        HistoryBox.IsChecked = saved;
        HistoryHelp.Text = LocalizationService.Shared.Get(saved ? "Editor.ExportArchiveHistoryHelp" : "Editor.ExportArchiveNoHistory");
    }

    private void OnChooseClick(object? sender, RoutedEventArgs e) => Close((bool?)(HistoryBox.IsChecked == true));

    private void OnCancelClick(object? sender, RoutedEventArgs e) => Close(null);
}
