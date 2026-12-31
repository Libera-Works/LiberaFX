using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Layout;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using Dock.Model.Core;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Procedural;
using LiberaFx.Views.Windows;

/// <summary>
/// Pages screenshots of the Procedural Model Flow workspace (docs/site/images/editor/procedural-model-flow-*.png), of one
/// Procedural Material as Stack and as Nodes (procedural-material-stack-*.png, procedural-material-nodes-*.png) and of a
/// model with branches (procedural-model-nodes-*.png), in English and Japanese, in the default scheme. Run with an isolated
/// LIBERAFX_DATA_ROOT.
/// </summary>
internal static class ProceduralDocumentationCapture
{
    public static void Capture(string directory)
    {
        if (!Path.IsPathFullyQualified(directory) || Directory.Exists(directory))
            throw new ArgumentException("Supply an absolute, new documentation capture directory.");
        Directory.CreateDirectory(directory);
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = ThemeSettingsService.SmokyQuartz });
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
                CaptureMaterial(directory, language);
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

    // #114: a soft glow with noise in it. Its Invert, Multiply and Saturate are one Calculation button in the stack.
    private static void CaptureMaterial(string directory, string language)
    {
        var main = new MainViewModel { SelectedColorScheme = ThemeSettingsService.SmokyQuartz };
        var window = new MainWindow { Width = 1500, Height = 960, DataContext = main, ShowActivated = false };
        window.Show();
        try
        {
            Pump(window);
            var graph = main.RequireGraph();
            graph.NavigateToGraph(0);
            graph.EnterLayer(GraphLayer.Effect);
            var material = graph.CreateNode(new("ProceduralMaterial"), 100, 100).Id;
            static ProceduralPixelOperation Operation(string name, uint a = 0, uint b = 0) =>
                ProceduralResourceSchema.CreatePixel((uint)Array.IndexOf(ProceduralResourceSchema.PixelNames, name), 0) with { InputA = a, InputB = b };
            var ramp = Operation("ColorRamp", 5);
            new[] { .7f, .08f, .01f, 0, 1, .85f, .35f, 1 }.CopyTo(ramp.Values, 0);
            graph.ApplyProceduralRecipe(graph.GetNode(material), new ProceduralRecipe { OutputRegister = 6, Operations =
                [Operation("Radial"), Operation("Noise") with { Mode = NoiseCard.Fbm }, Operation("Invert", 1), Operation("Multiply", 3, 2), Operation("Saturate", 4), ramp] });
            graph.OpenCardDisplay(graph.GetNode(material), nodes: false);
            // The cards and the settings have the room of the panes that have nothing to show here.
            var factory = (DockFactory)main.Layout.Factory!;
            foreach (var id in new[] { "Timeline", "Curves", "Resources", "History", "EngineConnection" }) factory.CloseDockable(factory.Tools.Single(item => item.Id == id));
            // Both languages with the focus in the Inspector: a focused document has another tab.
            var inspector = factory.Tools.Single(item => item.Id == "Properties");
            factory.SetActiveDockable(inspector);
            factory.SetFocusedDockable((IDock)inspector.Owner!, inspector);
            // The tab keeps the width it had before the star of a changed document, and cuts the star off.
            Pump(window);
            foreach (var part in window.GetVisualDescendants().OfType<Layoutable>().ToArray()) part.InvalidateMeasure();

            Settle(window, 1500);
            Save("material-stack");
            graph.SwitchCardDisplay(nodes: true);
            Pictures(graph);
            Settle(window, 700);
            Save("material-nodes");
            // #192: a model with branches.
            graph.NavigateToGraph(0);
            graph.EnterLayer(GraphLayer.Effect);
            var flowers = graph.CreateNode(new("ProceduralModel"), 100, 400);
            graph.ApplyProceduralGraph(flowers, ParticleSamples.Create(ParticleSamples.PetalsName).Nodes.Single(node => ProceduralGraph.IsModel(node.Kind)).ChildGraph!);
            graph.OpenCardDisplay(graph.GetNode(flowers.Id), nodes: true);
            Pictures(graph);
            Settle(window, 700);
            Save("model-nodes");
            graph.NavigateToGraph(0);
            graph.EnterLayer(GraphLayer.Effect);
            var tornado = graph.CreateNode(new("ProceduralModel"), 100, 700);
            graph.ApplyProceduralGraph(tornado, ParticleSamples.Create(ParticleSamples.TornadoName).Nodes.First(node => ProceduralGraph.IsModel(node.Kind)).ChildGraph!);
            graph.OpenCardDisplay(graph.GetNode(tornado.Id), nodes: false);
            Settle(window, 1500);
            Save("model-sweep");
            graph.NavigateToGraph(0);
            graph.EnterLayer(GraphLayer.Effect);
            var wave = graph.CreateNode(new("ProceduralModel"), 100, 1000);
            graph.ApplyProceduralGraph(wave, ParticleSamples.Create(ParticleSamples.DomeBurstName).Nodes.Single(node => ProceduralGraph.IsModel(node.Kind) && node.Name == "Wave").ChildGraph!);
            graph.OpenCardDisplay(graph.GetNode(wave.Id), nodes: false);
            Settle(window, 1500);
            Save("model-revolve");
        }
        finally { window.Close(); }

        // Each node draws its small picture in the background, on a busy PC long after the canvas stands.
        void Pictures(GraphWorkspaceViewModel shown) => DocumentationPicture.WaitFor(window,
            () => shown.Nodes.Any(node => node.HasPicture) && shown.Nodes.All(node => !node.HasPicture || node.Picture is not null), "the pictures on the nodes");

        void Save(string display)
        {
            using var bitmap = new RenderTargetBitmap(new PixelSize(1500, 960));
            bitmap.Render(window);
            bitmap.Save(Path.Combine(directory, $"procedural-{display}-{language}.png"), PngBitmapEncoderOptions.Default);
        }
    }

    private static void Settle(Window window, int milliseconds = 700) => DocumentationPicture.Ready(window, milliseconds);

    private static void Pump(Window window) => DocumentationPicture.Pump(window);
}
