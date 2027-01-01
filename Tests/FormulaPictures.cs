using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media.Imaging;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

/// <summary>#621: every state of a formula in a field as a picture, in both languages, dark and light, at a usual and at the least width of the Inspector.</summary>
internal static class FormulaPictures
{
    public static void Run()
    {
        if (Environment.GetEnvironmentVariable("LIBERAFX_FORMULA_PICTURES") is not { Length: > 0 } folder) return;
        Directory.CreateDirectory(folder);
        var themes = new ThemeSettingsService();
        var first = themes.Current;
        try
        {
            foreach (var (scheme, look) in new[] { (ThemeSettingsService.SmokyQuartz, "dark"), (ThemeSettingsService.Moonstone, "light") })
            {
                themes.Apply(first with { ColorScheme = scheme });
                foreach (var language in new[] { "ja", "en" })
                {
                    FormulaFieldTests.Speak(language);
                    foreach (var (width, size) in new[] { (460d, "wide"), (LiberaFx.ViewModels.Main.DockFactory.LeastInspectorWidth, "narrow") })
                        Inspector(width, Path.Combine(folder, $"{look}-{language}-{size}-"));
                    Card(Path.Combine(folder, $"{look}-{language}-card.png"));
                }
            }
        }
        finally
        {
            themes.Apply(first);
            FormulaFieldTests.Speak("en");
        }
    }

    /// <summary>The picture of authoring.md: the field with a whole formula, as somebody writes it.</summary>
    internal static void Documentation(string folder)
    {
        foreach (var language in new[] { "en", "ja" })
        {
            FormulaFieldTests.Speak(language);
            var all = Path.Combine(folder, "formula-" + language + "-");
            Inspector(460, all);
            DocumentationPicture.Upper(all + "3-whole-edited.png", Path.Combine(folder, $"formula-field-{language}.png"), 460);
        }
    }

    private static void Inspector(double width, string name) => FormulaFieldTests.WithInspector(width, 620, (window, view, graph) =>
    {
        FormulaClock.Set(1.2);
        var named = graph.CreateNode(new("Clamp"));
        named.Name = "limits";
        var node = graph.CreateNode(new("CurlNoise"));
        graph.SelectNode(node);
        FormulaFieldTests.Pump(window);
        var vector = FormulaFieldTests.RowOf(view, "position");
        var parameter = (NodeParameterEditorViewModel)vector.DataContext!;
        (parameter.X, parameter.Y, parameter.Z) = ("0", "6", "0");
        var number = view.GetVisualDescendants().OfType<ParameterRow>().First(row => row.DataContext is NodeParameterEditorViewModel { Type: "float", CanHaveFormula: true });
        var single = (NodeParameterEditorViewModel)number.DataContext!;
        void Shot(string state)
        {
            FormulaFieldTests.Wait(window);
            Save(window, name + state + ".png");
        }
        vector.Classes.Set("selected", true);
        Shot("1-numbers");
        parameter.Y = "=sin(time * 4) * 3 + 5";
        Shot("2-one-part");
        FormulaFieldTests.Part<Button>(vector, "FormulaButton").Command!.Execute(null);
        Shot("3-whole-edited");
        window.FocusManager?.Focus(null);
        vector.Classes.Set("selected", false);
        single.ValueText = "=1.5 + sin(time * 3) * 0.5";
        Shot("4-rest");
        parameter.TypeFormula(-1, "vector3(sin(tmie), 6, 0)", 14);
        parameter.EndTyping();
        Shot("5-mistake");
        single.FormulaCommand.Execute(null);
        single.FormulaCommand.Execute(null);
        FormulaFieldTests.Wait(window);
        var box = FormulaFieldTests.Boxes(number).Single(item => item.Name == "FormulaBox");
        box.Focus();
        box.SelectAll();
        FormulaFieldTests.Type(box, "time * cla");
        Shot("6-list");
        FormulaFieldTests.Press(box, Key.Tab);
        Shot("7-arguments");
        FormulaFieldTests.Press(box, Key.Escape);
    });

    private static void Card(string file)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var clock = graph.CreateNode(new("Clamp"), 40, 60);
        clock.Name = "limits";
        var noise = graph.CreateNode(new("CurlNoise"), 420, 60);
        var constant = graph.CreateNode(new("FloatX3"), 40, 330);
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Width = 900, Height = 620, Content = view };
        window.Show();
        try
        {
            using (var row = new NodeParameterEditorViewModel(graph, noise, noise.RowParameters.First(item => item.Id == "position"))) row.Y = "=limits * 2";
            using (var row = new NodeParameterEditorViewModel(graph, constant, constant.RowParameters[0])) row.X = "=sin(time)";
            FormulaFieldTests.Wait(window);
            Save(window, file);
        }
        finally { window.Close(); }
    }

    internal static void Save(Window window, string file)
    {
        // What the window shows, with the lists over it: a RenderTargetBitmap leaves their text out.
        var visual = Avalonia.Rendering.Composition.ElementComposition.GetElementVisual(window)!;
        var taken = visual.Compositor.CreateCompositionVisualSnapshot(visual, 2);
        while (!taken.IsCompleted) { Avalonia.Threading.Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
        using var whole = taken.Result;
        whole.Save(file, PngBitmapEncoderOptions.Default);
    }
}
