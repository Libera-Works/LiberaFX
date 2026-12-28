using System.Runtime.InteropServices;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Services.Settings;
using LiberaFx.Tests;
using LiberaFx.Views.Windows;

/// <summary>An input of one line has one height in the whole editor, whatever stands beside it, and does not cut its text.</summary>
internal static class InputHeightTests
{
    // Whole pixels of the screen make it a little more at 125 % and 150 %.
    private const double Tallest = InputSize.Height + .9;

    public static void Run()
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_INPUT_HEIGHT_PICTURES") is { Length: > 0 } folder)
        {
            InputHeightPictures.Write(folder);
            return;
        }
        Middle();
        var wrong = new Dictionary<string, string>(StringComparer.Ordinal);
        int screens = 0, inputs = 0;
        LanguageWindowsTests.Tour((screen, window) =>
        {
            ++screens;
            foreach (var scale in OperatingSystem.IsWindows() ? new[] { 1, 1.25, 1.5 } : [0])
            {
                if (scale > 0) Scale(window, scale);
                foreach (var input in window.GetVisualDescendants().OfType<Control>().Where(input => IsOneLine(input)))
                {
                    ++inputs;
                    var fault = High(input) is > Tallest and var high ? $"is {high:F1} high" : HasFixedHeight(input) ? "has a Height, so it cannot grow with the font" : Cut(input);
                    if (fault is not null) wrong.TryAdd(Place(input), $"{fault} at {scale:P0} ({screen})");
                }
            }
        });
        Console.WriteLine($"Input height: {screens} screens, {inputs} inputs of one line, {wrong.Count} wrong.");
        if (wrong.Count != 0)
            throw new InvalidOperationException("Inputs of one line that are too tall or cut their text:" + string.Concat(wrong.Select(item => $"{Environment.NewLine}  {item.Key} {item.Value}")));
        if (inputs < 500) throw new InvalidOperationException("The tour did not show the editor's inputs.");
        LargestFont();
    }

    // The boxes grow with the font of the settings, and there is room for them where they stand.
    private static void LargestFont()
    {
        var resources = Application.Current!.Resources;
        var wrong = new Dictionary<string, string>(StringComparer.Ordinal);
        var grown = 0;
        try
        {
            LanguageWindowsTests.Tour((screen, window) =>
            {
                // Every window is laid out again when a font is set, so only where a new editor or dialog has put the font of the settings back.
                if (resources["EditorBodyFontSize"] is not ThemeSettings.MaximumFontSize)
                {
                    ThemeSettingsService.ApplyFonts(resources, new ThemeSettingsService().Current with { FontSize = ThemeSettings.MaximumFontSize });
                    Pump(window);
                }
                foreach (var input in window.GetVisualDescendants().OfType<Control>().Where(input => IsOneLine(input, ThemeSettings.MaximumFontSize)))
                {
                    if (input.Bounds.Height > Tallest) grown++;
                    var place = input.GetVisualParent() as Control;
                    var fault = Cut(input) ?? (place is Panel and not Canvas && place.Bounds.Height > 0 && input.Bounds.Bottom > place.Bounds.Height + 1 ? $"ends at {input.Bounds.Bottom:F1} in a {place.GetType().Name} of {place.Bounds.Height:F1}" : null);
                    if (fault is not null) wrong.TryAdd(Place(input), $"{fault} ({screen})");
                }
            });
        }
        finally { ThemeSettingsService.ApplyFonts(resources, new ThemeSettingsService().Current); }
        Console.WriteLine($"Input height with the largest font: {grown} inputs grew, {wrong.Count} wrong.");
        if (wrong.Count != 0)
            throw new InvalidOperationException("Inputs that are cut with the largest font:" + string.Concat(wrong.Select(item => $"{Environment.NewLine}  {item.Key} {item.Value}")));
        if (grown < 200) throw new InvalidOperationException("The inputs do not grow with the font.");
    }

    // #598: as many free pixels above the digits as below them, one more on one side when the number is odd, and one for the rounding of the line.
    private static void Middle()
    {
        ThemeSettingsService.ApplyFonts(Application.Current!.Resources, new ThemeSettingsService().Current); // the padding follows the font
        var text = new TextBox { Text = "0123456789", Width = 160 };
        var arrows = new NumericUpDown { Value = 123456789, Width = 200, FormatString = "0" };
        var bare = new NumericUpDown { Value = 123456789, Width = 160, ShowButtonSpinner = false, FormatString = "0" };
        var lines = new TextBox { Text = "0123456789", Width = 160, Height = 80, AcceptsReturn = true };
        var inspector = new StackPanel { Children = { lines } };
        inspector.Classes.Add("editor-inspector");
        var window = new Window { Width = 260, Height = 260, Content = new StackPanel { Spacing = 8, Children = { text, arrows, bare, inspector } } };
        window.Show();
        try
        {
            foreach (var scale in OperatingSystem.IsWindows() ? new[] { 1, 1.25, 1.5 } : [0])
            {
                if (scale > 0) Scale(window, scale);
                Pump(window);
                if (lines.GetVisualDescendants().OfType<Avalonia.Controls.Presenters.TextPresenter>().Single() is var first && first.TranslatePoint(default, lines)!.Value.Y > 8)
                    throw new InvalidOperationException($"A box of several lines starts its text at {first.TranslatePoint(default, lines)!.Value.Y:F1}, not at the top.");
                foreach (var control in new Control[] { text, arrows, bare })
                {
                    var middle = InputHeightPictures.Measure(control as TextBox ?? control.GetVisualDescendants().OfType<TextBox>().First());
                    Console.WriteLine($"Digits in a {control.GetType().Name} at {scale:P0}: {middle}.");
                    if (middle.Digits < 8 || Math.Abs(middle.Above - middle.Below) > 2)
                        throw new InvalidOperationException($"The digits are not in the middle of a {control.GetType().Name} at {scale:P0}: {middle}.");
                }
            }
        }
        finally { window.Close(); }
    }

    private static bool HasFixedHeight(Control input) => input is (TextBox or ComboBox or NumericUpDown) && !double.IsNaN(input.Height);

    private static bool IsOneLine(Control control) => IsOneLine(control, ThemeSettings.DefaultFontSize);

    private static bool IsOneLine(Control control, double font) => control.IsEffectivelyVisible && control.Bounds.Height > 0 && control switch
    {
        TextBox box => !box.AcceptsReturn && box.TextWrapping == Avalonia.Media.TextWrapping.NoWrap && box.FontSize <= font,
        ComboBox box => box.FontSize <= font,
        NumericUpDown => true,
        CheckBox => true,
        // The buttons with a text that stand beside the inputs.
        Button button => button.FontSize <= font && button.Content is string text && !text.Contains('\n') && (button.Classes.Contains("editor-action") || button.Classes.Contains("editor-tool") && button.GetVisualAncestors().OfType<Border>().Any(part => part.Classes.Contains("editor-toolbar-group"))),
        _ => false
    };

    // The label of a check box may have several lines; the part with the box itself is one line.
    private static double High(Control input) => input is CheckBox
        ? input.GetVisualDescendants().OfType<Control>().First(part => part.Name == "NormalRectangle").GetVisualParent()!.Bounds.Height : input.Bounds.Height;

    // The line of text has its full height inside the box: the tails of g and y and the Japanese letters are in it.
    private static string? Cut(Control input) => input.GetVisualDescendants().OfType<ScrollViewer>().FirstOrDefault(part => part.Name == "PART_ScrollViewer") is { } text
        && input is TextBox { Text.Length: > 0 } && text.Extent.Height > text.Viewport.Height + .5 ? $"cuts its text ({text.Viewport.Height:F1} of {text.Extent.Height:F1})" : null;

    private static string Place(Control control) => string.Join(" < ", control.GetSelfAndVisualAncestors().OfType<Control>()
        .Where(item => item == control || item is UserControl or Window || item.Name is { Length: > 0 } name && !name.StartsWith("PART_", StringComparison.Ordinal)).Take(4)
        .Select(item => item.Name is { Length: > 0 } name ? name : item.GetType().Name));

    // What Windows sends when a window comes to a screen of another scale.
    internal static void Scale(Window window, double scale)
    {
        if (window.TryGetPlatformHandle() is not { } handle) return;
        var (at, size) = (window.Position, window.ClientSize);
        var place = new[] { at.X, at.Y, at.X + (int)(size.Width * scale), at.Y + (int)(size.Height * scale) };
        var dpi = (int)(96 * scale);
        SendMessage(handle.Handle, 0x02E0, dpi | dpi << 16, place);
        Pump(window);
        if (Math.Abs(window.RenderScaling - scale) > .01) throw new InvalidOperationException($"The window is at {window.RenderScaling:P0}, not at {scale:P0}.");
    }

    [DllImport("user32.dll", EntryPoint = "SendMessageW")]
    private static extern nint SendMessage(nint window, uint message, nint first, int[] second);

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 3; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }
}
