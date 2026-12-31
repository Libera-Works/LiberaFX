using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Media;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Assets;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Timeline;

namespace LiberaFx.Tests;

internal static partial class EditorSpacingTests
{
    public static void Run()
    {
        Scale();
        var wrong = new List<string>();
        double model = 0, boxes = 0;
        var bars = new List<(string Name, Border Bar, double Height)>();
        Places((name, view, _) =>
        {
            void Bar(string which, Border bar)
            {
                bars.Add((which, bar, bar.Bounds.Height));
                foreach (var button in bar.GetVisualDescendants().OfType<Button>().Where(button => button.IsEffectivelyVisible && button.Classes.Contains("editor-tool")))
                {
                    // Easy to hit: never smaller than the tools of the F-Curve window (30 x 20).
                    if (button.Bounds.Height < 23.5 || button.Bounds.Width < 29.5) wrong.Add($"{which}: {button.Name ?? AutomationProperties.GetName(button)} is only {button.Bounds.Size}.");
                    if (button.TranslatePoint(default, bar) is { } at && (at.Y < 0 || at.Y + button.Bounds.Height > bar.Bounds.Height + .5)) wrong.Add($"{which}: {button.Name ?? AutomationProperties.GetName(button)} is cut.");
                }
            }
            switch (view)
            {
                case Views.Windows.MainWindow window: Bar("the main menu", window.FindControl<Border>("MenuBar")!); break;
                case GraphEditorView graph when name == "breadcrumbs":
                    Bar("the breadcrumbs", graph.FindControl<Border>("BreadcrumbBar")!);
                    Bar("the tools of the graph", graph.FindControl<Border>("GraphToolbar")!);
                    break;
                case NodePropertiesView inspector: Bar("the Inspector", inspector.GetVisualDescendants().OfType<Border>().First(bar => bar.Classes.Contains("editor-bar"))); break;
                case CurveEditorView curves: 
                    // Its row of buttons, and its row of number boxes below.
                    var rows = curves.GetVisualDescendants().OfType<Border>().Where(bar => bar.Classes.Contains("editor-bar")).Take(2).ToArray();
                    (model, boxes) = (rows[0].Bounds.Height, rows[1].Bounds.Height);
                    break;
                case ProjectResourcesView resources:
                    var list = resources.FindControl<Control>("ResourceList")!;
                    var above = resources.IsVisible && name == "resources" ? resources.FindControl<Control>("SearchRow")! : resources.GetVisualDescendants().OfType<CheckBox>().First(box => box.IsEffectivelyVisible);
                    var end = above.TranslatePoint(new Point(0, above.Bounds.Height), resources)!.Value.Y;
                    var header = resources.GetVisualDescendants().OfType<ResourceListHeader>().Single();
                    var start = list.TranslatePoint(default, resources)!.Value.Y - (header.IsVisible ? header.Bounds.Height : 0);
                    if (start - end is < 0 or > 9) wrong.Add($"{name}: {start - end:F1} between the row above and the list.");
                    break;
            }
            // A button looks like one on its ground, by its fill or its line.
            foreach (var button in view.GetVisualDescendants().OfType<Button>().Where(button => button.IsEffectivelyVisible && button.IsEffectivelyEnabled && button.Content is string text && text.Any(char.IsLetter) && !button.Classes.Contains("editor-tool") && button.GetType() == typeof(Button)))
            {
                var ground = Ground(button);
                var seen = Math.Max(Contrast(button.Background, ground), button.BorderThickness.Left > 0 ? Contrast(button.BorderBrush, ground) : 1);
                if (seen < 1.8 && button.FindAncestorOfType<ResourceListHeader>() is null) wrong.Add($"{name}: \"{button.Content}\" is hard to see as a button ({seen:F2} : 1).");
            }
        });
        Console.WriteLine($"  F-Curve: buttons {model:F1}, boxes {boxes:F1}; " + string.Join(", ", bars.Select(bar => $"{bar.Name} {bar.Height:F1}")));
        foreach (var (name, _, height) in bars) if (height > model) wrong.Add($"{name} is {height:F1} high, the row of buttons of the F-Curve window {model:F1}.");
        if (bars.Select(bar => bar.Name).Distinct().Count() != 4 || model < 20) wrong.Add("Not every bar was seen.");
        if (wrong.Count != 0) throw new InvalidOperationException("Spacing of the editor:\n" + string.Join("\n", wrong.Distinct()));
        Console.WriteLine("Editor spacing: bars, their buttons, the Resource window, buttons on grey and the numbers of a scale passed.");
    }

    // The numbers beside a scale: 0 is 0, and two lines never have one number.
    private static void Scale()
    {
        foreach (var step in new[] { .0002, .01, .1, .5, 2, 50 })
            foreach (var start in new[] { -.3, -7.1, 0, 3.3 })
            {
                var texts = ScaleText.Lines(start * step, (start + 12) * step, step).Select(line => ScaleText.Of(line.Value, step)).ToArray();
                if (texts.Length is < 12 or > 13 || texts.Distinct().Count() != texts.Length || texts.Contains("-0")) throw new InvalidOperationException($"Scale by {step} from {start}: " + string.Join(" ", texts));
            }
        if (ScaleText.Of(-0.0, 1) != "0") throw new InvalidOperationException("-0 is written.");
    }

    private static Color Ground(Visual visual)
    {
        foreach (var parent in visual.GetVisualAncestors())
            if ((parent switch { Border border => border.Background, Panel panel => panel.Background, Avalonia.Controls.Primitives.TemplatedControl control => control.Background, _ => null }) is ISolidColorBrush { Color.A: 255, Opacity: 1 } brush)
                return brush.Color;
        return Colors.Black;
    }

    private static double Contrast(IBrush? brush, Color ground)
    {
        if (brush is not ISolidColorBrush solid) return 1;
        var part = solid.Color.A / 255.0 * solid.Opacity;
        byte Mix(byte from, byte to) => (byte)Math.Round(from + (to - from) * part);
        return ThemeSettingsService.Contrast(Color.FromRgb(Mix(ground.R, solid.Color.R), Mix(ground.G, solid.Color.G), Mix(ground.B, solid.Color.B)), ground);
    }
}
