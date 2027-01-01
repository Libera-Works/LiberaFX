using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Media.Imaging;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

/// <summary>#357: which image nodes are a single value, checked against what the runtime computes, and the two looks of their pictures.</summary>
internal static class SingleValuePictureTests
{
    private const uint Uv = 0, Constant = 1, Radial = 5, Add = 17, ColorRamp = 27, ParticleParam = 38;

    public static void Run()
    {
        Rules();
        Values();
        Setting();
        Clicks();
        Console.WriteLine("Single values passed: rules of the node files against the runtime, setting, click and drag on a picture.");
    }

    private static void Rules()
    {
        var images = GraphNodeDefinition.All.Where(definition => definition.PixelOperator is not null).ToArray();
        var missing = images.SelectMany(definition => (definition.OutputPorts ?? []).Where(port => port.SingleValue is null)
            .Select(port => definition.Kind.Value + "." + port.Id)).ToArray();
        Require(images.Length > 40 && missing.Length == 0, "Outputs of image nodes without \"singleValue\" in their node file: " + string.Join(", ", missing));
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var material = graph.CreateNode(new("ProceduralMaterial"));
        var texture = graph.CreateNode(new("ProceduralTexture"));
        var problems = new List<string>();
        var evaluated = 0;
        foreach (var definition in images)
            for (var output = 0; output < definition.OutputPorts!.Count; output++)
            {
                var (kind, port) = (ProceduralPixelGraph.Operator(definition.Kind)!.Value, definition.OutputPorts[output]);
                if (port.SingleValue is not { } rule || !rule.Always && rule.Inputs.Count == 0) continue;
                // Every choice of the node (the kinds of noise, of tiles ...). Inputs that the rule names read a gradient, the others the UV.
                for (var mode = 0; mode < 16; mode++)
                {
                    var op = ProceduralResourceSchema.CreatePixel(kind, 0) with { InputA = 0, InputB = 0, InputC = 0, Mode = mode };
                    foreach (var input in rule.Inputs)
                        op = ProceduralResourceSchema.WithPixelInput(op, definition.InputPorts!.TakeWhile(item => item.Id != input).Count(), 1);
                    var recipe = new ProceduralRecipe { Operations = [ProceduralResourceSchema.CreatePixel(Radial, 0), op], OutputRegister = PixelSource.Of(2, output),
                        Repeat = kind == ProceduralResourceSchema.LastPictureKind ? new() { Start = 1, Next = 1, Steps = 1, Cells = 16 } : null };
                    ProceduralTexturePreviewFrame frame;
                    try { frame = Render(graph, ProceduralResourceSchema.IsTextureOnly(kind) ? texture : material, recipe); }
                    catch (InvalidDataException) when (mode > 0) { break; } // no such choice
                    evaluated++;
                    Require(SingleValueRule.Shows(recipe), $"{definition.Kind.Value}.{port.Id} must count as a single value here.");
                    // The colours are multiplied by the alpha, so one number in all channels is its own square in the colours. Both
                    // are rounded to 8 bits: half a step of the alpha is up to one step of its square, and that has half a step of its own.
                    if (frame.ValueRange is null && frame.Pixels.Chunk(4).Any(pixel => pixel[0] != pixel[1] || pixel[1] != pixel[2] ||
                        Math.Abs(pixel[0] - pixel[3] * pixel[3] / 255f) > 1.51f))
                        problems.Add($"{definition.Kind.Value}.{port.Id} (choice {mode})");
                }
            }
        Require(evaluated > 40 && problems.Count == 0, "The node files call these single values, but their channels differ: " + string.Join(", ", problems));
    }

    private static ProceduralTexturePreviewFrame Render(GraphWorkspaceViewModel graph, GraphNodeViewModel material, ProceduralRecipe recipe)
    {
        graph.ApplyProceduralRecipe(material, recipe);
        return ProceduralTexturePreview.Render(graph.CreateSnapshot().Nodes.Single(node => node.Id == material.Id), .25, CancellationToken.None, 32);
    }

    private static void Values()
    {
        static ProceduralPixelOperation Op(uint kind, uint a = 0, uint b = 0) => ProceduralResourceSchema.CreatePixel(kind, 0) with { InputA = a, InputB = b };
        static bool Shows(params ProceduralPixelOperation[] operations) => SingleValueRule.Shows(new() { Operations = operations, OutputRegister = (uint)operations.Length });
        static ProceduralPixelOperation Colour(float red, float others) => Op(Constant) with { Values = [red, others, others, others, .. new float[8]] };
        Require(Shows(Colour(.3f, .3f)) && !Shows(Colour(.4f, .3f)), "A Constant counts by its four channels.");
        Require(!Shows(Colour(.3f, .3f) with { Exposed = 1 }), "A channel that is a pin can get another value.");
        var ramp = Op(ColorRamp) with { Values = [0, 0, 0, 0, 1, 1, 1, 1, 0, 1, 0, 0] };
        Require(Shows(ramp) && !Shows(ramp with { Values = [0, 0, 0, 0, 1, .5f, 0, 1, 0, 1, 0, 0] }), "A Color Ramp counts by its end colours.");
        Require(Shows(ramp with { Keys = [new(.5f, .2f, .2f, .2f, .2f)] }) && !Shows(ramp with { Keys = [new(.5f, .2f, .2f, .2f, 1)] }), "A Color Ramp counts by the keys between, too.");
        Require(Shows(Op(ParticleParam)) && !Shows(Op(ParticleParam) with { ParameterWidth = 3 }), "A particle parameter counts by its width.");
        Require(Shows(Op(Radial), Op(Radial), Op(Add, 1, 2)) && !Shows(Op(Radial), Op(Uv), Op(Add, 1, 2)) && !Shows(Op(Radial), Op(Add, 1)),
            "A sum counts when both inputs do; an input without a wire reads the UV.");
        Require(!Shows(Op(Uv)), "A UV is not a single value.");
    }

    private static void Setting()
    {
        var path = Path.Combine(AppDataDirectory.Root, "single-values", Guid.NewGuid().ToString("N") + ".json");
        var settings = new NodePictureSettingsService(path);
        Require(settings is { OpaqueSingleValues: true, SingleValueLook: 0 }, "Single values are opaque at first.");
        settings.SingleValueLook = 1;
        Require(!new NodePictureSettingsService(path).OpaqueSingleValues, "The setting must be kept.");
        File.WriteAllText(path, "broken");
        Require(new NodePictureSettingsService(path).OpaqueSingleValues, "A broken file gives the default.");
    }

    private static void Clicks()
    {
        var before = NodePictureSettingsService.Shared.OpaqueSingleValues;
        NodePictureSettingsService.Shared.OpaqueSingleValues = true;
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        var constant = ProceduralResourceSchema.CreatePixel(Constant, 0) with { Values = [.5f, .5f, .5f, .5f, .. new float[8]] };
        graph.ApplyProceduralRecipe(graph.GetNode(id), new() { Operations = [constant, ProceduralResourceSchema.CreatePixel(Uv, 0)], OutputRegister = 1 });
        var view = new GraphEditorView { DataContext = graph };
        var window = new Window { Content = view, Width = 1300, Height = 900 };
        window.Show();
        try
        {
            graph.OpenProceduralEditor(graph.GetNode(id));
            CardGraphTests.Pump(window, () => graph.IsCardStackOpen);
            graph.SwitchCardDisplay(true);
            CardGraphTests.Pump(window, () => graph.IsCardGraph && graph.Nodes.All(node => node.Picture is not null));
            var (one, uv, result) = (Node("ImageConstant"), Node("ImageUV"), Node("ImageResult"));
            var (step, x, y) = (graph.History.CurrentNodeId, one.X, one.Y);
            Require(Middle(one) == (128, 255), $"0.5 must be an opaque grey, not {Middle(one)}.");
            // Half of the light is 188 of 255 on a screen; half of it is covered.
            Require(Middle(result) == (94, 128), $"The Result is a colour and stays transparent, not {Middle(result)}.");
            Require(one.PictureTip is not null && result.PictureTip is null && uv.PictureTip is null, "Only a picture with two looks says that a click switches.");
            Press(one, default);
            Require(one.IsSelected && Middle(one) == (64, 128), $"A click must select the node and show it transparent, not {Middle(one)}.");
            var picture = uv.Picture;
            Press(uv, default);
            Require(uv.IsSelected && !one.IsSelected && ReferenceEquals(uv.Picture, picture), "A click on a colour only selects.");
            Require(graph.History.CurrentNodeId == step && one.X == x && one.Y == y, "A click is no step of the history and moves nothing.");
            NodePictureSettingsService.Shared.OpaqueSingleValues = false;
            Press(one, default);
            Require(Middle(one) == (128, 255), "A clicked picture keeps its own choice when the setting changes.");
            Press(one, new(60, 30));
            CardGraphTests.Pump(window, () => one.X != x);
            Require(one.X > x && one.Y > y && Middle(one) == (128, 255) && graph.History.CurrentNodeId != step, "A drag must move the card and not switch its picture.");
            graph.SwitchCardDisplay(false);
            CardGraphTests.Pump(window, () => graph.IsCardStackOpen);
            graph.SwitchCardDisplay(true);
            CardGraphTests.Pump(window, () => graph.IsCardGraph && graph.Nodes.All(node => node.Picture is not null));
            Require(Middle(Node("ImageConstant")) == (64, 128), "Opening the graph again must follow the setting.");
        }
        finally
        {
            window.Close();
            NodePictureSettingsService.Shared.OpaqueSingleValues = before;
        }

        GraphNodeViewModel Node(string kind) => graph.Nodes.Single(node => node.BaseDefinition.Kind.Value == kind);

        void Press(GraphNodeViewModel node, Vector drag)
        {
            var card = view.GetVisualDescendants().OfType<GraphNodeView>().Single(item => ReferenceEquals(item.DataContext, node));
            var image = card.GetVisualDescendants().OfType<Image>().Single(item => item.Name == "NodePicture");
            var start = image.TranslatePoint(new(10, 10), window)!.Value;
            var pointer = new Pointer(1, PointerType.Mouse, true);
            var pressed = new PointerPointProperties(RawInputModifiers.LeftMouseButton, PointerUpdateKind.LeftButtonPressed);
            image.RaiseEvent(new PointerPressedEventArgs(image, pointer, window, start, 0, pressed, KeyModifiers.None));
            foreach (var part in new[] { .1, 1 })
                if (drag != default)
                    image.RaiseEvent(new PointerEventArgs(InputElement.PointerMovedEvent, image, pointer, window, start + drag * part, 1,
                        new PointerPointProperties(RawInputModifiers.LeftMouseButton, PointerUpdateKind.Other), KeyModifiers.None));
            image.RaiseEvent(new PointerReleasedEventArgs(image, pointer, window, start + drag, 2,
                new PointerPointProperties(RawInputModifiers.None, PointerUpdateKind.LeftButtonReleased), KeyModifiers.None, MouseButton.Left));
            CardGraphTests.Pump(window, () => true);
        }
    }

    // Blue and alpha of the pixel in the middle.
    private static (int Blue, int Alpha) Middle(GraphNodeViewModel node)
    {
        using var buffer = ((WriteableBitmap)node.Picture!).Lock();
        var at = buffer.Address + buffer.Size.Height / 2 * buffer.RowBytes + buffer.Size.Width / 2 * 4;
        return (System.Runtime.InteropServices.Marshal.ReadByte(at), System.Runtime.InteropServices.Marshal.ReadByte(at + 3));
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
