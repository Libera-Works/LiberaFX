using System.Text;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Windows;

// #445, #352: what the author sees of an engine's report: the counts beside the cards and in the Debug panel, only when asked for,
// and the line that leads to the node of an error. With a folder it also writes the pictures.
internal static class PreviewReportViewTests
{
    public static void Run(string? pictures)
    {
        _ = new ThemeSettingsService();
        var main = new MainViewModel { SelectedColorScheme = ThemeSettingsService.SmokyQuartz };
        var window = new MainWindow { Width = 1440, Height = 900, DataContext = main, ShowActivated = false };
        window.Show();
        try
        {
            var file = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "PreviewReport.lfxproj");
            using (var saved = File.Create(file)) ParticleSamples.SaveAsync(saved, ParticleSamples.SoundSignalsName).GetAwaiter().GetResult();
            GodotPackagePreviewTests.RunWithDispatcher(main.OpenLocalProjectAsync(file));
            var graph = main.RequireGraph();
            graph.EnterLayer(GraphLayer.Effect);
            var (burn, hit) = (graph.Nodes.Single(node => node.Name == "Burn"), graph.Nodes.Single(node => node.Name == "Hit"));
            main.ShowDockPanel("EngineConnection");
            Settle(window);

            var peer = Guid.NewGuid();
            main.PreviewTelemetry.Connect(peer, 3, _ => Task.CompletedTask);
            Require(main.PreviewTelemetry.Receive(peer, Encoding.UTF8.GetBytes("""{"type":"hello","version":1,"engine":"Godot","role":"editor","capabilities":["statistics"]}""")), "hello");
            Report($$"""{"signals":[{"node":"{{burn.Id}}","count":1},{"node":"{{hit.Id}}","count":12}]}""");
            Require(main.SentSignals.Count == 0 && graph.SentSignals.Count == 0, "Nothing is shown before the author asks for it.");

            var pane = window.GetVisualDescendants().OfType<PreviewPaneView>().Single();
            var box = pane.GetVisualDescendants().OfType<CheckBox>().Single(item => Equals(item.Content, LocalizationService.Shared.Get("SentSignals.Show")));
            Require(box.IsChecked == false, "Off at every start.");
            box.IsChecked = true;
            Settle(window);
            Require(main.SentSignals.Select(row => (row.Name, row.Count)).SequenceEqual([("Burn", "1"), ("Hit", "12")]),
                "The list: " + string.Join(", ", main.SentSignals.Select(row => row.Name + " " + row.Count)));
            Thread.Sleep(1000);
            Report($$"""{"signals":[{"node":"{{burn.Id}}","count":1},{"node":"{{hit.Id}}","count":36}]}""");
            Require(graph.JustSentSignals.SetEquals([hit.Id]) && graph.SentSignals[hit.Id] == 36, "Only Hit was sent since the report before.");
            Require(!main.CanShowPlayFailure && main.PlayFailure == "", main.PlayFailure);
            graph.SelectNode(hit);
            View().FrameAll();
            Save("sent-signals");

            // The error of a node in the particle's Update.
            var sparks = graph.Nodes.Single(node => node.Name == "Sparks");
            var update = sparks.ChildGraph!.Nodes.Single(node => node.Name == "Update");
            var wrong = update.ChildGraph!.Nodes.Single(node => node.Name == "Age ÷ Life");
            box.IsChecked = false;
            Report($$"""{"failure":{"result":9,"nodes":["{{wrong.Id}}"]},"signals":[]}""");
            Require(main.PlayFailure.Contains("Age ÷ Life", StringComparison.Ordinal) && main.CanShowPlayFailure && graph.FailedNodes.Contains(sparks.Id), main.PlayFailure);
            var line = window.FindControl<TextBlock>("PlayFailureText")!;
            Settle(window);
            Require(line.IsEffectivelyVisible && line.Bounds.Width > 300 && line.TranslatePoint(new(300, 0), window) is { X: < 1440, Y: < 900 }, "The message has room in a window of 1440 x 900.");
            Save("play-error-outside");
            main.ShowPlayFailureCommand.Execute(null);
            Settle(window);
            Require(graph.Nodes.Any(node => node.Id == wrong.Id) && graph.FailedNodes.Contains(wrong.Id), "The button leads to the node.");
            Save("play-error");
            Report("""{"signals":[]}""");
            Require(main.PlayFailure == "" && graph.FailedNodes.Count == 0, "The mark goes with the error.");

            void Report(string effect)
            {
                Require(main.PreviewTelemetry.Receive(peer, Encoding.UTF8.GetBytes(
                    $$$"""{"type":"statistics","programSequence":1,"counters":{},"limits":{},"effects":[{{{effect}}}]}""")), "The report was refused.");
                main.RefreshPreviewConnections(); // as the preview server does
                Dispatcher.UIThread.RunJobs(); // the bar of a sent Signal stays for one second
            }
        }
        finally
        {
            window.Close();
            main.DisposeStorageFiles();
        }
        Console.WriteLine("Preview report views passed.");

        GraphEditorView View() => window.GetVisualDescendants().OfType<GraphEditorView>().First(view => view.IsEffectivelyVisible);

        void Save(string name)
        {
            if (pictures is null) return;
            window.UpdateLayout();
            Dispatcher.UIThread.RunJobs();
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
            bitmap.Render(window);
            Directory.CreateDirectory(pictures);
            bitmap.Save(Path.Combine(pictures, name + ".png"), PngBitmapEncoderOptions.Default);
        }
    }

    private static void Settle(Window window)
    {
        for (var pass = 0; pass < 12; pass++)
        {
            Dispatcher.UIThread.RunJobs();
            window.UpdateLayout();
            Thread.Sleep(30);
        }
        Dispatcher.UIThread.RunJobs();
    }

    private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
}
