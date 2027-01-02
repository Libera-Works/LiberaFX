using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Appearance;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

/// <summary>#464: the pins and wires of a picture's graph have the colour of their type, seen in every scheme and by people who do not tell red from green.</summary>
internal static class PictureTypeColorsTests
{
    /// <summary>With a folder it writes a picture of a graph in a dark and in a light scheme.</summary>
    public static void Run(string? folder)
    {
        var service = new ThemeSettingsService();
        var first = service.Current;
        try
        {
            foreach (var scheme in service.ColorSchemes)
            {
                service.Apply(first with { ColorScheme = scheme, AccentPalette = AccentPalette.SchemeDefault });
                Seen(scheme);
            }
            service.Apply(first with { ColorScheme = ThemeSettingsService.SmokyQuartz });
            Used();
            Shown(folder, "dark");
            service.Apply(first with { ColorScheme = ThemeSettingsService.Moonstone });
            Shown(folder, "light");
        }
        finally { service.Apply(first); }
        Console.WriteLine("The colours of the types of a picture's pins and wires passed.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static Color Of(string type) => ((ISolidColorBrush)PictureTypeColors.Brush(type)!).Color;

    private static void Seen(string scheme)
    {
        var resources = Application.Current!.Resources;
        foreach (var ground in new[] { "EditorGraphCanvasBrush", "SystemRegionColor", "SystemAltHighColor" })
        {
            if (!resources.TryGetValue(ground, out var value) || (value is Color plain ? plain : (value as ISolidColorBrush)?.Color) is not { } back) continue; // the scheme System has those of the theme
            foreach (var type in PictureTypeColors.Types)
                Require(ThemeSettingsService.Contrast(Of(type), back) >= 3, $"{scheme}: {type} has a contrast of {ThemeSettingsService.Contrast(Of(type), back):F2} on {ground}, not 3.");
        }
        foreach (var (who, eye) in Eyes)
            for (var i = 0; i < PictureTypeColors.Types.Count; i++)
                for (var j = 0; j < i; j++)
                {
                    var (a, b) = (PictureTypeColors.Types[i], PictureTypeColors.Types[j]);
                    var apart = Apart(See(Of(a), eye), See(Of(b), eye));
                    Require(apart >= .1, $"{scheme}: {a} and {b} look alike for {who} ({apart:F3}).");
                }
    }

    // What the eye makes of linear red, green and blue (Machado, Oliveira and Fernandes 2009, the whole defect).
    private static readonly (string Who, double[] Matrix)[] Eyes =
    [
        ("everybody", [1, 0, 0, 0, 1, 0, 0, 0, 1]),
        ("people without red cones", [.152286, 1.052583, -.204868, .114503, .786281, .099216, -.003882, -.048116, 1.051998]),
        ("people without green cones", [.367322, .860646, -.227968, .280085, .672501, .047413, -.011820, .042940, .968881])
    ];

    private static double[] See(Color color, double[] eye)
    {
        double Linear(byte value) => value / 255.0 is var part && part <= .04045 ? part / 12.92 : Math.Pow((part + .055) / 1.055, 2.4);
        double[] light = [Linear(color.R), Linear(color.G), Linear(color.B)];
        return [.. Enumerable.Range(0, 3).Select(row => Math.Clamp(Enumerable.Range(0, 3).Sum(index => eye[row * 3 + index] * light[index]), 0, 1))];
    }

    // The distance in Oklab; .02 is just seen side by side.
    private static double Apart(double[] a, double[] b)
    {
        static double[] Lab(double[] c)
        {
            var l = Math.Cbrt(.4122214708 * c[0] + .5363325363 * c[1] + .0514459929 * c[2]);
            var m = Math.Cbrt(.2119034982 * c[0] + .6806995451 * c[1] + .1073969566 * c[2]);
            var s = Math.Cbrt(.0883024619 * c[0] + .2817188376 * c[1] + .6299787005 * c[2]);
            return [.2104542553 * l + .7936177850 * m - .0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + .4505937099 * s, .0259040371 * l + .7825956000 * m - .8086757660 * s];
        }
        return Math.Sqrt(Lab(a).Zip(Lab(b), (x, y) => (x - y) * (x - y)).Sum());
    }

    private static GraphWorkspaceViewModel Picture()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.EnterGraph(graph.CreateNode(new("ProceduralTexture"), 0, 0));
        return graph;
    }

    private static IBrush Pin(GraphNodeViewModel node, string port) => node.Definition.OutputPorts!.Single(item => item.Id == port) is var pin ? node.PinBrush(pin.Category, pin.PortType) : null!;

    private static void Used()
    {
        var graph = Picture();
        var (uv, noise, sum) = (graph.CreateNode(new("ImageUV"), 0, 300), graph.CreateNode(new("ImageNoise"), 300, 300), graph.CreateNode(new("ImageAdd"), 600, 300));
        Require(ReferenceEquals(Pin(uv, "value"), PictureTypeColors.Brush("FloatX2")) && ReferenceEquals(Pin(noise, "value"), PictureTypeColors.Brush("Float")), "A UV and a number have colours of their own.");
        Require(noise.Pins.Any(pin => ReferenceEquals(pin.Brush, PictureTypeColors.Brush("FloatX2"))), "Small cards have the same colours.");
        void Connect(GraphNodeViewModel from, string port) => Require(graph.TryConnectNodes(from, sum, out var error, targetPortId: port, sourcePortId: "value"), $"{from.Name} -> Add: {error}");
        Connect(noise, "a");
        Connect(uv, "b");
        sum = graph.GetNode(sum.Id);
        Require(sum.PictureOutputType("value") == "FloatX2" && ReferenceEquals(Pin(sum, "value"), PictureTypeColors.Brush("FloatX2")) &&
            sum.Pins.Any(pin => !pin.IsInput && ReferenceEquals(pin.Brush, PictureTypeColors.Brush("FloatX2"))), "The colour follows the type that the wires give.");
        var widths = PictureTypeColors.Types.Select(type => PictureTypeColors.Wire(type)!.Thickness).ToArray();
        Require(widths.SequenceEqual(widths.Order()) && widths.Take(4).Distinct().Count() == 4, "A wire is wider the more numbers it carries.");
        Require(PictureTypeColors.Brush("Bool") is null && PictureTypeColors.Wire(null) is null, "What is no value of a picture has the colour of every other value.");
        // Every other graph is as it was.
        graph.NavigateToGraph(0);
        var number = graph.CreateNode(GraphNodeKind.Float);
        Require(ReferenceEquals(number.PortBrush, ThemeSettingsService.EditorBrush("GraphParameter")) && number.PictureOutputType(null) is null, "Other graphs keep their two colours.");
    }

    private static void Shown(string? folder, string name)
    {
        var graph = Picture();
        foreach (var node in graph.Nodes.ToArray()) graph.MoveNode(node, 760, 40);
        GraphNodeViewModel Add(string kind, double x, double y) => graph.CreateNode(new(kind), x, y);
        var (uv, noise, ramp) = (Add("ImageUV", 20, 40), Add("ImageNoise", 260, 40), Add("ImageColorRamp", 520, 40));
        Add("ImageNormalMap", 520, 320);
        Add("ImageConstant", 20, 320);
        void Connect(GraphNodeViewModel from, GraphNodeViewModel to, string port) => Require(graph.TryConnectNodes(from, to, out var error, targetPortId: port, sourcePortId: "value"), $"{from.Name} -> {to.Name}: {error}");
        Connect(uv, noise, "uv");
        Connect(noise, ramp, "a");
        if (graph.Nodes.FirstOrDefault(node => node.BaseDefinition.Kind.Value == "ImageResult") is { } result && !graph.Connections.Any(wire => wire.Target == result && wire.TargetPortId == "color")) Connect(ramp, result, "color");
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1100, Height = 680, ShowActivated = false };
        window.Show();
        try
        {
            for (var frame = 0; frame < 10; frame++) { window.UpdateLayout(); Dispatcher.UIThread.RunJobs(); }
            var fills = view.GetVisualDescendants().OfType<Ellipse>().Where(dot => dot.Width == 9).Select(dot => dot.Fill).ToHashSet();
            foreach (var type in new[] { "Float", "FloatX2", "FloatX3", "Color" })
                Require(fills.Contains(PictureTypeColors.Brush(type)), $"{name}: no pin on a card has the colour of {type}.");
            if (folder is null) return;
            Directory.CreateDirectory(folder);
            using var bitmap = new RenderTargetBitmap(new PixelSize(1100, 680));
            bitmap.Render(window);
            bitmap.Save(System.IO.Path.Combine(folder, $"picture-types-{name}.png"), PngBitmapEncoderOptions.Default);
        }
        finally { window.Close(); }
    }
}
