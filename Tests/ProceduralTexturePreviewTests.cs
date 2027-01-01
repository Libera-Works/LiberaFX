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
        LiberaFx.Tests.ColorDisplayTests.Run();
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
        // The size of a saved PNG: the same picture with more pixels.
        var large = ProceduralTexturePreview.Render(snapshot, 0, CancellationToken.None, 1024);
        var middle = (512 * 1024 + 512) * 4;
        if (large is not { Width: 1024, Height: 1024 } || large.Pixels[middle + 3] < 245 || large.Pixels[3] != 0)
            throw new InvalidOperationException("The picture for a file must be the preview at the asked size.");
        var animatedNode = ProceduralPixelGraph.WithRecipe(new GraphNodeSnapshot(Guid.NewGuid(), new("ProceduralTexture"), "Animated", 0, 0,
            node.PortType, node.Definition.PortCategory), new ProceduralRecipe
                { Operations = [ProceduralResourceSchema.CreatePixel(2, 0)], OutputRegister = 1 });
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

        MaterialShowsItsTexture();
        // Before UnreadableGraph: that broken picture's queued preview may still run after its view closed, and its InvalidDataException
        // would be counted here.
        MissingNativeLibraryGracefulFallback();
        UnreadableGraph();

        Console.WriteLine("Local procedural texture preview: runtime pixels, transparency, animation and UI lifetime passed.");
    }

    // The preview of a material draws the textures wired to it as they are, not as a new texture.
    private static void MaterialShowsItsTexture()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var texture = graph.CreateNode(new("ProceduralTexture"));
        var material = graph.CreateNode(new("ProceduralMaterial"));
        graph.ApplyProceduralRecipe(material, new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(30, 0)], OutputRegister = 1 });
        if (!graph.TryConnectNodes(texture, material, out var problem, targetPortId: "texture0", sourcePortId: "value")) throw new InvalidOperationException(problem);
        var green = ProceduralResourceSchema.CreatePixel(1, 0);
        graph.ApplyProceduralRecipe(texture, new ProceduralRecipe { Operations = [green with { Values = [0, 1, 0, 1, .. new float[8]] }], OutputRegister = 1 });
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1120, Height = 760 };
        window.Show();
        try
        {
            view.Open(graph, material.Id);
            window.UpdateLayout();
            var image = view.GetVisualDescendants().OfType<Image>().Single(item => item.Name == "TexturePreviewImage");
            var watch = Stopwatch.StartNew();
            while (image.Source is null && watch.Elapsed < TimeSpan.FromSeconds(10)) { Dispatcher.UIThread.RunJobs(); Thread.Sleep(5); }
            if (image.Source is not Avalonia.Media.Imaging.WriteableBitmap bitmap) throw new InvalidOperationException("The material has no preview.");
            using var pixels = bitmap.Lock();
            var corner = new byte[4];
            System.Runtime.InteropServices.Marshal.Copy(pixels.Address, corner, 0, 4);
            if (corner[0] != 0 || corner[1] < 250 || corner[2] != 0 || corner[3] < 250)
                throw new InvalidOperationException($"A material's preview must show the texture wired to it: {string.Join(',', corner)}.");
        }
        finally { Close(view, window); }
    }

    // A graph with an image node that is not installed opens with a message and stays as it is.
    private static void UnreadableGraph()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var node = graph.CreateNode(new("ProceduralTexture"));
        var saved = graph.CreateSnapshot();
        var owner = saved.Nodes.Single();
        var stranger = GraphNodeDefinition.Find(new GraphNodeKind("ComposeVector4"))!; // no node of a picture
        var child = owner.ChildGraph!;
        var broken = saved with { Nodes = [owner with { ChildGraph = child with { Nodes = child.Nodes.Select(item => item.Kind.Value != "ImageInvert" ? item
            : item with { Kind = stranger.Kind, PortType = stranger.PortType, PortCategory = stranger.PortCategory, Parameters = null }).ToArray(), Connections = child.Connections.Where(edge =>
                child.Nodes.Single(item => item.Id == edge.TargetNodeId).Kind.Value != "ImageInvert").Select(edge => edge with { SourcePortId =
                child.Nodes.Single(item => item.Id == edge.SourceNodeId).Kind.Value == "ImageInvert" ? stranger.OutputPorts?[0].Id : edge.SourcePortId }).ToArray() } }] };
        graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(broken);
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1120, Height = 760 };
        window.Show();
        try
        {
            view.Open(graph, node.Id);
            window.UpdateLayout(); Dispatcher.UIThread.RunJobs();
            if (!view.GetVisualDescendants().OfType<TextBlock>().Any(text => text.Name == "UnreadableGraph"))
                throw new InvalidOperationException("The cards must say why they cannot show an image graph.");
            if (!GraphSnapshot.ContentEquals(broken, graph.CreateSnapshot()))
                throw new InvalidOperationException("Opening an image graph that cannot be shown must not change it.");
        }
        finally { Close(view, window); }
    }

    // The previews of this test end here: a late error must not reach the next test, which watches for errors.
    private static void Close(ProceduralWorkspaceView view, Window window)
    {
        view.CloseWorkspace();
        window.Close();
        var watch = Stopwatch.StartNew();
        while (view.RunningPreviews > 0)
        {
            if (watch.Elapsed > TimeSpan.FromSeconds(60)) throw new TimeoutException("A preview does not end after its view is closed.");
            Dispatcher.UIThread.RunJobs();
            Thread.Sleep(5);
        }
    }

    private static void MissingNativeLibraryGracefulFallback()
    {
        var previous = Environment.GetEnvironmentVariable("LIBERAFX_PREVIEW_NATIVE_LIBRARY");
        var missingPath = Path.Combine(Path.GetTempPath(), "missing-liberafx-native-" + Guid.NewGuid().ToString("N") + ".dll");
        var thrown = (string?)null;
        void OnFirstChance(object? sender, System.Runtime.ExceptionServices.FirstChanceExceptionEventArgs args)
        {
            if (args.Exception is InvalidDataException) thrown ??= args.Exception.Message + Environment.NewLine + new System.Diagnostics.StackTrace(1);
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
                if (thrown is not null)
                    throw new InvalidOperationException("Opening a procedural material without a native DLL must not throw InvalidDataException: " + thrown);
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
            // The preview's particle is white, at half of a life of one second; its seed is 0.5, its custom values are 0.
            // The value is in every channel, and the pixels are multiplied by their alpha.
            var example = kind switch { 33 or 34 or 36 => .5, 35 or 37 => 1, _ => 0 };
            if (particleFrame.Pixels.Where((value, at) => Math.Abs(value - 255 * (at % 4 == 3 ? example : example * example)) > 1).Any())
                throw new InvalidOperationException($"Pixel operation {kind} must preview its particle value as {example}, not {particleFrame.Pixels[2]}, alpha {particleFrame.Pixels[3]}.");
        }
        // The small picture on a node of a material: Core refused every one with a value that only a material has.
        for (uint kind = 0; kind < 256; kind++)
            if (ProceduralResourceSchema.IsMaterialOnly(kind))
            {
                graph.ApplyProceduralRecipe(materialNode, new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(kind, 0)], OutputRegister = 1 });
                ProceduralTexturePreview.Render(graph.CreateSnapshot().Nodes.Single(n => n.Id == materialNode.Id), 0, CancellationToken.None, 16, partial: true);
            }
        // builtin:distortion-ring writes an offset and no alpha: the picture shows values around grey, not an empty square.
        graph.ApplyProceduralRecipe(materialNode, ProceduralResourceSchema.MaterialPreset(ProceduralResourceSchema.DistortionRingPreset));
        var ring = graph.CreateSnapshot().Nodes.Single(n => n.Id == materialNode.Id);
        var values = ProceduralTexturePreview.Render(ring, 0, CancellationToken.None, 64);
        var (left, right, centre) = (values.Pixels[(32 * 64 + 11) * 4 + 2], values.Pixels[(32 * 64 + 52) * 4 + 2], values.Pixels[(32 * 64 + 32) * 4 + 2]);
        if (values.ValueRange is not (> .02f and <= .0301f) || left > 60 || right < 195 || centre is < 126 or > 129 || values.Pixels[3] != 255)
            throw new InvalidOperationException("A material without alpha must show its values: black left, grey in the middle, white right.");
        var input = ProceduralTexturePreview.Render(ring, 0, CancellationToken.None, 64, asInput: true);
        // Red is the offset to the right as it is, 0.03 at most and nothing to the left; alpha stays 0, and does not take the colour away.
        if (input.ValueRange is not null || input.Pixels[(32 * 64 + 11) * 4 + 2] != 0 || input.Pixels[(32 * 64 + 52) * 4 + 2] is < 5 or > 8 || input.Pixels.Where((_, at) => at % 4 == 3).Any(alpha => alpha != 0))
            throw new InvalidOperationException("A material must sample the values themselves, also where the texture has no alpha.");

    }
}
