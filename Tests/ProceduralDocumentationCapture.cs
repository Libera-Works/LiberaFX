using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Procedural;

/// <summary>
/// Pages screenshots of the Procedural Model Flow workspace (docs/site/images/editor/procedural-model-flow-*.png),
/// in English and Japanese, LiberaDark. Run with an isolated LIBERAFX_DATA_ROOT.
/// </summary>
internal static class ProceduralDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = "LiberaDark" });
        var text = LocalizationService.Shared;
        var originalLanguage = text.SelectedLanguage;
        var originalNodeLanguage = text.SelectedNodeLanguage;
        try
        {
            foreach (var language in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == language);
                CaptureLanguage(directory, language);
            }
        }
        finally
        {
            text.SelectedNodeLanguage = originalNodeLanguage;
            text.SelectedLanguage = originalLanguage;
        }
    }

    private static void CaptureLanguage(string directory, string language)
    {
        var sample = ProceduralSamples.Create("Slash");
        GraphValidator.ValidateDocument(sample);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(sample);
        var model = graph.Nodes.Single(node => ProceduralResourceSchema.Name(node.Definition.Kind) == "ProceduralModel");
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1100, Height = 760, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, model.Id);
            Pump(window);
            var flow = view.GetVisualDescendants().OfType<StackPanel>().Single(panel => panel.Name == "FlowPanel");
            var modifierCard = flow.Children.OfType<Button>().Skip(1).FirstOrDefault();
            if (modifierCard is not null)
                modifierCard.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Settle(window);
            using var bitmap = new RenderTargetBitmap(new PixelSize(1100, 760));
            bitmap.Render(view);
            bitmap.Save(Path.Combine(directory, $"procedural-model-flow-{language}.png"), PngBitmapEncoderOptions.Default);
        }
        finally
        {
            view.CloseWorkspace();
            window.Close();
        }
    }

    private static void Settle(Window window)
    {
        var until = DateTime.UtcNow + TimeSpan.FromMilliseconds(400);
        while (DateTime.UtcNow < until)
        {
            Pump(window);
            Thread.Sleep(25);
        }
        Pump(window);
    }

    private static void Pump(Window window)
    {
        for (var pass = 0; pass < 3; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
        }
    }
}
