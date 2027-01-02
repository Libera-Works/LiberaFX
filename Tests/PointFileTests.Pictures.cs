using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Views.PointSets;

namespace LiberaFx.Tests;

internal static partial class PointFileTests
{
    /// <summary>The card, Node Properties and the viewer in English and Japanese, to look at.</summary>
    private static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        var text = LocalizationService.Shared;
        var (language, nodes) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        var folder = Folder();
        try
        {
            foreach (var id in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == id);
                foreach (var full in new[] { true, false })
                {
                    var (graph, card, _) = Open(folder);
                    var path = Path.Combine(folder, "shell.ply");
                    using (var asset = EditorAssets.Open("Samples", "Shell", ".ply"))
                    using (var file = File.Create(path)) asset.CopyTo(file);
                    if (full) Wait(graph.ReadPointFileAsync(card, new(path)));
                    var name = full ? "" : "-empty";
                    PointSetCardStatsOf(Shot(graph, card));
                    Save(new() { Width = 900, Height = 560, Content = new LayerFlowView { DataContext = graph } }, $"point-file-card{name}-{id}");
                    graph.SelectNode(card);
                    Save(new() { Width = 420, Height = 900, Content = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new ActiveGraphProvider(graph)) } }, $"point-file-properties{name}-{id}");
                    if (!full) continue;
                    var viewer = new PointSetViewerWindow("Shell", PointSetViewerWindow.SourceModel(graph.CreateCurrentSnapshot(),
                        graph.Nodes.Single(node => node.Definition.Kind.Value == PointSetTable.OutputKind).Id)!) { Width = 1200, Height = 700 };
                    Save(viewer, $"point-file-viewer-{id}", viewer.LoadAsync);
                }
                foreach (var (name, file) in new[] { ("obj", Path.Combine(folder, "figure.obj")), ("spread", Path.Combine(folder, "figure.obj")), ("cloud", Path.Combine(folder, "shell.ply")) })
                {
                    File.WriteAllText(Path.Combine(folder, "figure.obj"), FigureObj([-1, 2, 3], 1, false));
                    var model = new PointFileImportViewModel([file, Path.Combine(folder, "other.obj")], Path.Combine(folder, "project"));
                    if (name == "spread") model.Settings = model.Settings with { From = LiberaFx.Services.PointSets.Files.PointFilePlaces.Surface, Count = 3000 };
                    Save(new PointFileImportWindow(model), $"point-file-import-{name}-{id}", model.RefreshAsync);
                }
                // A file whose points have more values, two of them chosen.
                var (values, valueCard, _) = Open(folder);
                var valueFile = Path.Combine(folder, "values.ply");
                File.WriteAllBytes(valueFile, ValuesPly());
                Wait(values.ReadPointFileAsync(valueCard, new(valueFile, Values: "Brightness=intensity\nVelocity=v")));
                values.SelectNode(valueCard);
                Save(new() { Width = 420, Height = 900, Content = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new ActiveGraphProvider(values)) } }, $"point-file-values-{id}");
            }
        }
        finally
        {
            (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodes);
            Directory.Delete(folder, true);
        }

        void Save(Window window, string name, Func<Task>? load = null)
        {
            window.Show();
            try
            {
                if (load is not null) Wait(load());
                for (var i = 0; i < 40; i++) { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); Thread.Sleep(5); }
                using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Width, (int)window.Height));
                bitmap.Render(window);
                bitmap.Save(Path.Combine(directory, name + ".png"), PngBitmapEncoderOptions.Default);
            }
            finally { window.Close(); }
        }
    }
}
