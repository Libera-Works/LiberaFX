using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

/// <summary>#346: the numbers of a colour are linear light. Every place that shows one converts it for the screen in the same way, and none of them changes a number.</summary>
internal static class ColorDisplayTests
{
    private static readonly RgbaColor Half = new(.5, .25, 0, 1);

    public static void Run()
    {
        Require(Half.Preview is { R: 188, G: 137, B: 0, A: 255 }, $"Half of the light is shown as {Half.Preview}, not as 188 of 255.");
        Require((Half with { R = 1, G = .5, A = .5 }).Preview is { R: 255, G: 188, A: 128 }, "The opacity is no light: it is not converted.");
        Require(new RgbaColor(4, 2, 0, 1).Preview == new RgbaColor(1, .5, 0, 1).Preview, "A light above 1 does not show its hue.");
        for (var code = 0; code < 256; code++)
        {
            var color = Avalonia.Media.Color.FromArgb(255, (byte)code, (byte)code, (byte)code);
            Require(RgbaColor.FromScreen(color).Preview == color, $"The code {code:X2} does not come back.");
        }
        Window();
        Pictures();
        Steps();
    }

    private static void Window()
    {
        var exact = new RgbaColor(.123456789, .25, 3, 1);
        var window = new ColorEditorWindow(exact);
        try
        {
            window.Show();
            Dispatcher.UIThread.RunJobs();
            var picker = window.FindControl<UeColorPickerView>("Picker")!;
            var swatches = window.GetVisualDescendants().OfType<ColorSwatch>().Where(swatch => swatch.Name is "CurrentSwatch" or "OldSwatch" or "NewSwatch").ToArray();
            Require(swatches.Length == 3 && swatches.All(swatch => swatch.Color == exact.Preview), "The swatches of the color window do not agree.");
            var hex = picker.GetVisualDescendants().OfType<TextBox>().Single(box => box.Name == "HexBox");
            hex.RaiseEvent(new RoutedEventArgs(InputElementLostFocus));
            Require(picker.SelectedColor == exact, $"A hex code that nobody changed changes the color to {picker.SelectedColor}.");
            hex.Text = "808080";
            hex.RaiseEvent(new RoutedEventArgs(InputElementLostFocus));
            Require(Math.Abs(picker.SelectedColor.R - .21586) < 1e-4 && hex.Text == "808080FF", $"The code 808080 is a screen color, not {picker.SelectedColor}.");
        }
        finally { window.Close(); }
    }

    private static readonly RoutedEvent InputElementLostFocus = Avalonia.Input.InputElement.LostFocusEvent;

    private static void Pictures()
    {
        // A Color with an opacity of 1, drawn as the picture of a texture.
        var definition = GraphNodeDefinition.Find(new("ProceduralTexture"))!;
        var color = ProceduralResourceSchema.CreatePixel(1, 0) with { Values = [.5f, .25f, 0, 1] };
        var node = ProceduralPixelGraph.WithRecipe(new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, "Half", 0, 0, definition.PortType, definition.PortCategory),
            new ProceduralRecipe { Operations = [color], OutputRegister = 1 });
        var frame = ProceduralTexturePreview.Render(node, 0, default, 16);
        Require(frame.Pixels.Take(4).SequenceEqual(new byte[] { 0, 64, 128, 255 }), $"The numbers of the picture are {string.Join(", ", frame.Pixels.Take(4))}.");
        Require(First(ProceduralPictureFile.ToBitmap(frame)) is [0, 137, 188, 255], "The picture on a card and its swatch do not agree.");
        using var file = new MemoryStream(ProceduralPictureFile.ToPng(frame));
        using var saved = WriteableBitmap.Decode(file);
        Require(Bytes(saved).Contains((byte)128) && !Bytes(saved).Contains((byte)188), "A saved picture does not have the numbers.");
        Require(ProceduralTexturePreview.Render(node, 0, default, 16, asInput: true).Screen is null, "A material reads the numbers of a texture.");
    }

    // In the list of the steps a step that gives one number is a number, as on its card; one that gives a colour is a colour.
    private static void Steps()
    {
        ProceduralPixelOperation[] steps = [ProceduralResourceSchema.CreatePixel(1, 0) with { Values = [.5f, .25f, 0, 1, .. new float[8]] }, ProceduralResourceSchema.CreatePixel(1, 0) with { Values = [.25f, .25f, .25f, .25f, .. new float[8]] }];
        var graph = new ViewModels.Graph.GraphWorkspaceViewModel(new Models.Commands.UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = steps, OutputRegister = 1 });
        var view = new Views.Procedural.ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1100, Height = 900, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, id);
            T[] Find<T>(string name) where T : Control { Dispatcher.UIThread.RunJobs(); window.UpdateLayout(); return [.. view.GetVisualDescendants().OfType<T>().Where(item => item.Name == name)]; }
            byte[] expected = [0, 137, 188, 255, 16, 16, 16, 64], shown = [];
            for (var until = DateTime.UtcNow.AddSeconds(20); DateTime.UtcNow < until && shown.Length < expected.Length; Thread.Sleep(5))
                shown = [.. Find<Image>("StagePicture").Select(image => image.Source).OfType<WriteableBitmap>().SelectMany(Bytes)];
            Require(shown.SequenceEqual(expected), $"{Find<Image>("StagePicture").Length} steps: a colour and a number are shown as {string.Join(", ", shown)}, not as {string.Join(", ", expected)}.");
        }
        finally { view.CloseWorkspace(); window.Close(); }
    }

    private static byte[] First(WriteableBitmap bitmap) { using (bitmap) return Bytes(bitmap); }

    private static byte[] Bytes(WriteableBitmap bitmap)
    {
        using var buffer = bitmap.Lock();
        var bytes = new byte[4];
        System.Runtime.InteropServices.Marshal.Copy(buffer.Address, bytes, 0, 4);
        return bytes;
    }

    private static void Require(bool value, string message)
    {
        if (!value) throw new InvalidOperationException(message);
    }
}
