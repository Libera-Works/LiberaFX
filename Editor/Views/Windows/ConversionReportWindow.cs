using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using LiberaFx.Conversion;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Windows;

/// <summary>#564: what happened to a file of an earlier version when it was opened: first what needs a person, then how much changed by itself.</summary>
public sealed class ConversionReportWindow : Window
{
    private readonly string _fileName;
    private readonly ConvertedFile _conversion;
    private readonly StackPanel _body = new() { Spacing = 6, Margin = new Thickness(12) };

    public ConversionReportWindow(string fileName, ConvertedFile conversion)
    {
        (_fileName, _conversion) = (fileName, conversion);
        Width = 640;
        Height = 420;
        MinWidth = 320;
        MinHeight = 160;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        Content = new ScrollViewer { Content = _body };
        void OnLanguage(object? sender, EventArgs e) => Render();
        Opened += (_, _) => LocalizationService.Shared.LanguageChanged += OnLanguage;
        Closed += (_, _) => LocalizationService.Shared.LanguageChanged -= OnLanguage;
        Render();
    }

    private void Render()
    {
        var text = LocalizationService.Shared;
        Title = text.Get("Conversion.Title", _fileName);
        _body.Children.Clear();
        Line(text.Get("Conversion.Intro"));
        foreach (var kind in new[] { ConversionNoteKind.CouldNotConvert, ConversionNoteKind.PleaseCheck })
        {
            var notes = _conversion.Result.Notes.Where(note => note.Kind == kind).ToArray();
            if (notes.Length == 0) continue;
            Line($"{text.Get("Conversion." + kind)} ({notes.Length})", FontWeight.SemiBold);
            Line(text.Get($"Conversion.{kind}.Help"));
            foreach (var note in notes) Line($"{note.Path}: {note.Text}");
        }
        var changed = _conversion.Result.Notes.Where(note => note.Kind == ConversionNoteKind.Changed).ToArray();
        if (changed.Length == 0) return;
        Line($"{text.Get("Conversion.Changed")} ({changed.Length})", FontWeight.SemiBold);
        foreach (var group in changed.GroupBy(note => note.Text)) Line($"{group.Key} ({group.Count()})");
    }

    private void Line(string text, FontWeight weight = FontWeight.Normal) =>
        _body.Children.Add(new SelectableTextBlock { Text = text, TextWrapping = TextWrapping.Wrap, FontWeight = weight });
}
