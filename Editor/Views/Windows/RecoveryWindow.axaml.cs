using System.Collections.ObjectModel;
using System.Globalization;
using Avalonia.Controls;
using Avalonia.Interactivity;
using CommunityToolkit.Mvvm.ComponentModel;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;

namespace LiberaFx.Views.Windows;

/// <summary>#575: asks what to do with the work of an editor that ended without saving it. Closing the window keeps it for the next start.</summary>
public partial class RecoveryWindow : Window
{
    private readonly MainViewModel? _main;
    private readonly ObservableCollection<RecoveryRow> _rows = [];

    public RecoveryWindow()
    {
        InitializeComponent();
        Copies.ItemsSource = _rows;
    }

    internal RecoveryWindow(MainViewModel main, IEnumerable<RecoveredWork> work) : this()
    {
        _main = main;
        foreach (var item in work)
        {
            var row = new RecoveryRow(item);
            row.PropertyChanged += (_, _) => RefreshButtons();
            _rows.Add(row);
        }
        RefreshButtons();
    }

    private void RefreshButtons()
    {
        RestoreButton.IsEnabled = _rows.Any(row => row is { IsSelected: true, CanRestore: true });
        DeleteButton.IsEnabled = _rows.Any(row => row.IsSelected);
    }

    private async void OnRestoreClick(object? sender, RoutedEventArgs e)
    {
        Choices.IsEnabled = false;
        foreach (var row in _rows.Where(row => row is { IsSelected: true, CanRestore: true }).ToArray())
            try
            {
                await _main!.RestoreAsync(row.Work);
                _rows.Remove(row);
            }
            catch (Exception error) { row.SayUnreadable(error.Message); } // it stays in the list and on the disk
        Choices.IsEnabled = true;
        CloseWhenEmpty();
    }

    private void OnDeleteClick(object? sender, RoutedEventArgs e)
    {
        DeleteQuestion.Text = LocalizationService.Shared.Get("Recovery.DeleteQuestion", string.Join(", ", _rows.Where(row => row.IsSelected).Select(row => row.Name)));
        AskToDelete(true);
    }

    private void OnConfirmDeleteClick(object? sender, RoutedEventArgs e)
    {
        foreach (var row in _rows.Where(row => row.IsSelected).ToArray())
            try
            {
                _main!.DeleteRecoveredWork(row.Work);
                _rows.Remove(row);
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { row.Note = error.Message; }
        AskToDelete(false);
        CloseWhenEmpty();
    }

    private void OnKeepClick(object? sender, RoutedEventArgs e) => AskToDelete(false);
    private void OnLaterClick(object? sender, RoutedEventArgs e) => Close();

    private void AskToDelete(bool ask)
    {
        (DeleteQuestion.IsVisible, DeleteChoices.IsVisible, Choices.IsVisible, Copies.IsEnabled) = (ask, ask, !ask, !ask);
        if (ask) KeepButton.Focus();
    }

    private void CloseWhenEmpty()
    {
        if (_rows.Count == 0) Close();
        else RefreshButtons();
    }
}

public sealed class RecoveryRow : ObservableObject
{
    private bool _isSelected;
    private string _note;

    internal RecoveryRow(RecoveredWork work)
    {
        Work = work;
        var text = LocalizationService.Shared;
        CanRestore = _isSelected = work.Project is not null;
        Name = work.Copy.Name;
        Place = work.Copy.Original ?? text.Get("Recovery.NeverSaved");
        Time = text.Get("Recovery.Time", work.Copy.Time.ToLocalTime().ToString("g", CultureInfo.CurrentCulture));
        _note = work.Project is null ? text.Get("Recovery.Unreadable", work.Unreadable) : work.Original switch
        {
            RecoveredOriginal.SavedLater => text.Get("Recovery.SavedLater"),
            RecoveredOriginal.Gone => text.Get("Recovery.Gone"),
            RecoveredOriginal.Open => text.Get("Recovery.Open"),
            _ => ""
        };
    }

    internal RecoveredWork Work { get; }
    public bool CanRestore { get; private set; }
    public string Name { get; }
    public string Place { get; }
    public string Time { get; }
    public string Note { get => _note; internal set => SetProperty(ref _note, value); }
    public bool IsSelected { get => _isSelected; set => SetProperty(ref _isSelected, value); }

    internal void SayUnreadable(string reason)
    {
        (CanRestore, IsSelected) = (false, false);
        Note = LocalizationService.Shared.Get("Recovery.Unreadable", reason);
    }
}
