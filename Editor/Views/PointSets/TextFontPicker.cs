using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Templates;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.PointSets;

/// <summary>The font of a Text card (#116): the installed families, each in its own letters, a search field, and a font file.</summary>
internal sealed class TextFontPicker : Grid
{
    private readonly LocalizationService _text = LocalizationService.Shared;
    private readonly TextBox _search = new();
    private readonly ListBox _list = new();
    private readonly Button _file = new();
    private readonly string _emptyName;
    private readonly string? _projectFile;
    private readonly List<string> _fonts;
    private bool _filling;

    /// <summary>The chosen font, in the form of <see cref="TextFonts"/>.</summary>
    public string Chosen { get; private set; }
    public event Action? Changed;
    /// <summary>A sentence for the author when a file could not be used.</summary>
    public event Action<string>? Failed;

    /// <param name="emptyName">What the choice without a name is: the font of the editor, or no second font.</param>
    public TextFontPicker(string label, string chosen, string emptyName, string? projectFile)
    {
        (Chosen, _emptyName, _projectFile) = (chosen, emptyName, projectFile);
        _fonts = [.. ThemeSettingsService.InstalledFontFamilies()];
        Remember(chosen);
        RowDefinitions = new RowDefinitions("Auto,Auto,*,Auto");
        RowSpacing = 4;
        AutomationProperties.SetName(_search, $"{label}: {_text.Get("Text.Dialog.Search")}");
        AutomationProperties.SetName(_list, label);
        _search.PlaceholderText = _text.Get("Text.Dialog.Search");
        _search.TextChanged += (_, _) => Fill();
        _list.ItemTemplate = new FuncDataTemplate<string>((font, _) => new TextBlock
        {
            Text = Label(font), TextTrimming = TextTrimming.CharacterEllipsis,
            FontFamily = string.IsNullOrEmpty(font) || TextFonts.IsFile(font) ? FontFamily.Default : new FontFamily(font)
        });
        _list.SelectionChanged += (_, _) =>
        {
            if (_filling || _list.SelectedItem is not string font || font == Chosen) return;
            Chosen = font;
            Changed?.Invoke();
        };
        _file.Content = _text.Get("Text.Dialog.File");
        _file.HorizontalAlignment = HorizontalAlignment.Left;
        _file.Click += async (_, _) => await ChooseFileAsync();
        Control[] rows = [new TextBlock { Text = label }, _search, _list, _file];
        for (var i = 0; i < rows.Length; i++)
        {
            SetRow(rows[i], i);
            Children.Add(rows[i]);
        }
        Fill();
    }

    internal TextBox Search => _search;

    /// <summary>Takes a font as if it had been clicked.</summary>
    public void Choose(string font)
    {
        Remember(font);
        Chosen = font;
        Fill();
        Changed?.Invoke();
    }

    private string Label(string? font) => string.IsNullOrEmpty(font) ? _emptyName : TextFonts.DisplayName(font);

    // A file, or a family that this PC does not have, stands above the installed ones.
    private void Remember(string font)
    {
        if (font.Length > 0 && !_fonts.Contains(font, StringComparer.OrdinalIgnoreCase)) _fonts.Insert(0, font);
    }

    private void Fill()
    {
        var words = _search.Text?.Trim() ?? "";
        _filling = true;
        string[] shown = [.. _fonts.Prepend("").Where(font => font == Chosen || Label(font).Contains(words, StringComparison.OrdinalIgnoreCase))];
        _list.ItemsSource = shown;
        _list.SelectedItem = shown.FirstOrDefault(font => string.Equals(font, Chosen, StringComparison.OrdinalIgnoreCase));
        _filling = false;
        if (_list.SelectedItem is { } selected) _list.ScrollIntoView(selected);
    }

    private async Task ChooseFileAsync()
    {
        if (TopLevel.GetTopLevel(this) is not { } top) return;
        try
        {
            var files = await top.StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
            {
                Title = _text.Get("Text.Dialog.File"),
                FileTypeFilter = [new FilePickerFileType(_text.Get("Text.Dialog.FileType")) { Patterns = [.. TextFonts.FileTypes.Select(type => "*" + type)] }]
            });
            if (files.FirstOrDefault() is not { } selected) return;
            using (selected)
            {
                if (selected.TryGetLocalPath() is not { } path) return;
                var font = TextFonts.FileName(path, _projectFile);
                if (TextFonts.IsFile(font) && TextFonts.IsHere(font, _projectFile)) Choose(font);
                else Failed?.Invoke(_text.Get("Text.Dialog.BadFile", Path.GetFileName(path)));
            }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException)
        {
            Failed?.Invoke(ex.Message);
        }
    }
}
