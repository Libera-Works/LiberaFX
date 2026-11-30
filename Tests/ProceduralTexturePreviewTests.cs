using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Procedural;

internal static class ProceduralTexturePreviewTests
{
    public static void Run()
    {
        ParticleAttributes();
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(new("ProceduralTexture"));
        graph.ApplyProceduralRecipe(node, new ProceduralRecipe
        {
            Operations = [ProceduralResourceSchema.CreatePixel(5, 0), ProceduralResourceSchema.CreatePixel(25, 1)], OutputRegister = 2
        });
        var snapshot = graph.CreateSnapshot().Nodes.Single();
        var frame = ProceduralTexturePreview.Render(snapshot, 0, CancellationToken.None);
        var center = ((frame.Height / 2) * frame.Width + frame.Width / 2) * 4;
        if (frame.UsesTime || frame.Pixels[center + 3] < 245 || frame.Pixels[3] != 0 ||
            frame.Pixels[center] > frame.Pixels[center + 3])
            throw new InvalidOperationException($"Local preview must use the runtime radial mask and premultiplied transparency: animated={frame.UsesTime}, center={string.Join(',', frame.Pixels.Skip(center).Take(4))}, corner={string.Join(',', frame.Pixels.Take(4))}.");
        var animatedNode = new GraphNodeSnapshot(Guid.NewGuid(), new("ProceduralTexture"), "Animated", 0, 0,
            node.PortType, node.Definition.PortCategory, Parameters: [new("proceduralState", "proceduralState",
                System.Text.Json.JsonSerializer.SerializeToElement(ProceduralResourceSchema.Encode(new ProceduralRecipe
                { Operations = [ProceduralResourceSchema.CreatePixel(2, 0)], OutputRegister = 1 })))]);
        var animated = ProceduralTexturePreview.Render(animatedNode, 0, CancellationToken.None);
        var later = ProceduralTexturePreview.Render(animatedNode, 1, CancellationToken.None);
        if (!animated.UsesTime || animated.Pixels.SequenceEqual(later.Pixels))
            throw new InvalidOperationException("Local preview must reflect procedural animation time.");
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1120, Height = 760 };
        window.Show();
        try
        {
            view.Open(graph, node.Id);
            window.UpdateLayout();
            var watch = Stopwatch.StartNew();
            var preview = view.GetVisualDescendants().OfType<Image>().Single(image => image.Name == "TexturePreviewImage");
            var dispatcherFrame = new DispatcherFrame();
            var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(10) };
            timer.Tick += (_, _) => { if (preview.Source is not null || watch.Elapsed > TimeSpan.FromSeconds(10)) dispatcherFrame.Continue = false; };
            timer.Start();
            try { Dispatcher.UIThread.PushFrame(dispatcherFrame); }
            finally { timer.Stop(); }
            if (preview.Source is null)
                throw new InvalidOperationException("The texture Flow must display its local preview without an engine connection.");
            window.UpdateLayout();
            var directory = Path.Combine(Environment.CurrentDirectory, "build", "authoring-release");
            Directory.CreateDirectory(directory);
            using var image = new RenderTargetBitmap(new PixelSize(1120, 760));
            image.Render(view);
            image.Save(Path.Combine(directory, "local-texture-preview.png"), PngBitmapEncoderOptions.Default);
            view.CloseWorkspace();
            if (preview.Source is not null)
                throw new InvalidOperationException("Closing the Flow must release its local preview bitmap.");
        }
        finally { window.Close(); }
        var modelNode = graph.CreateNode(new("ProceduralModel"));
        var modelSnapshot = graph.CreateSnapshot().Nodes.Single(n => n.Id == modelNode.Id);
        var meshFrame = ProceduralMeshPreview.Render(modelSnapshot, 0, CancellationToken.None);
        if (meshFrame.Positions.Length < 9 || meshFrame.Indices.Length < 3)
            throw new InvalidOperationException("ProceduralModel default preview must produce visible geometry.");
        var materialNode = graph.CreateNode(new("ProceduralMaterial"));
        var materialSnapshot = graph.CreateSnapshot().Nodes.Single(n => n.Id == materialNode.Id);
        var materialFrame = ProceduralTexturePreview.Render(materialSnapshot, 0, CancellationToken.None);
        if (materialFrame.Pixels.Length != materialFrame.Width * materialFrame.Height * 4)
            throw new InvalidOperationException("ProceduralMaterial default preview must render pixels.");

        MissingNativeLibraryGracefulFallback();

        Console.WriteLine("Local procedural texture preview: runtime pixels, transparency, animation and UI lifetime passed.");
    }

    private static void MissingNativeLibraryGracefulFallback()
    {
        var previous = Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY");
        var missingPath = Path.Combine(Path.GetTempPath(), "missing-liberafx-native-" + Guid.NewGuid().ToString("N") + ".dll");
        var threw = false;
        void OnFirstChance(object? sender, System.Runtime.ExceptionServices.FirstChanceExceptionEventArgs args)
        {
            if (args.Exception is InvalidDataException) threw = true;
        }
        Environment.SetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY", missingPath);
        AppDomain.CurrentDomain.FirstChanceException += OnFirstChance;
        try
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
            var material = graph.CreateNode(new("ProceduralMaterial"));
            var view = new ProceduralWorkspaceView();
            var window = new Window { Content = view, Width = 1120, Height = 760 };
            window.Show();
            try
            {
                view.Open(graph, material.Id);
                Dispatcher.UIThread.RunJobs();
                window.UpdateLayout();
                if (threw)
                    throw new InvalidOperationException("Opening a procedural material without a native DLL must not throw InvalidDataException.");
            }
            finally
            {
                view.CloseWorkspace();
                window.Close();
            }
        }
        finally
        {
            AppDomain.CurrentDomain.FirstChanceException -= OnFirstChance;
            Environment.SetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY", previous);
        }
    }

    private static void ParticleAttributes()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var materialNode = graph.CreateNode(new("ProceduralMaterial"));
        foreach (var kind in new uint[] { 34, 33, 35, 36, 37, 38 })
        {
            graph.ApplyProceduralRecipe(materialNode, new ProceduralRecipe
            {
                Operations = [ProceduralResourceSchema.CreatePixel(kind, 0)], OutputRegister = 1
            });
            var particleFrame = ProceduralTexturePreview.Render(graph.CreateSnapshot().Nodes.Single(n => n.Id == materialNode.Id), 1, CancellationToken.None, 16);
            if (particleFrame.Pixels.Any(value => value != 0))
                throw new InvalidOperationException("Particle attributes must preview as zero without a particle instance.");
        }

    }
}
