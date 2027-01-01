using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Interactivity;
using Avalonia.Media.Imaging;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Commands;
using LiberaFx.Services.Project;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.ViewModels.Procedural;
using LiberaFx.Views.Controls;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Procedural;

namespace LiberaFx.Tests;

/// <summary>
/// The nodes Displace, Curve and Color Ramp with any number of keys (#114, #356): their values in a file, their programs, a ramp of
/// two keys as it was, the controls in cards and in the Inspector of Nodes, and the dark flame out of these nodes.
/// </summary>
internal static class PictureNodeTests
{
    private const uint Ramp = ProceduralResourceSchema.ColorRampKind, Curve = ProceduralResourceSchema.CurveKind, Displace = ProceduralResourceSchema.DisplaceKind;
    private static readonly ILookup<Guid, GraphConnectionSnapshot> NoWires = Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId);

    /// <summary>With a folder it also writes pictures of the controls, and the dark flames as a project and as programs.</summary>
    public static void Run(string? folder)
    {
        var text = LocalizationService.Shared;
        var original = text.SelectedLanguage;
        try
        {
            text.SelectedLanguage = text.Languages.Single(item => item.Id == "en");
            PictureMathsTests.Run(folder);
            TwoKeys();
            ManyKeys();
            WiredRamp();
            Curves();
            Displaces();
            Refusals();
            Flames(folder);
            Sizes(null);
            Card(null);
            Inspector(null);
            if (folder is not null)
                foreach (var language in new[] { "en", "ja" })
                {
                    text.SelectedLanguage = text.Languages.Single(item => item.Id == language);
                    Card(Path.Combine(folder, $"card-{language}"));
                    Inspector(Path.Combine(folder, $"nodes-{language}"));
                    Sizes(Path.Combine(folder, $"size-{language}"));
                }
        }
        finally { text.SelectedLanguage = original; }
        Console.WriteLine("Picture nodes passed: Displace, Curve, Color Ramp with many keys, two keys as before, cards, Nodes, the dark flame.");
    }

    // A ramp as files have it: ten numbers, no list of keys.
    private static void TwoKeys()
    {
        var op = Op(Ramp, [0], .1f, .2f, .3f, .4f, .5f, .6f, .7f, .8f, .2f, .9f);
        var node = Texture(op);
        var stored = Image(node, Ramp).Parameters!;
        Require(stored.Count == 10 && stored.All(value => value.Type == "float"), "A smooth ramp of two keys is saved as before.");
        var read = Read(node).Operations[0];
        Require(read.Values.SequenceEqual(op.Values) && read.Mode == 0 && read.Keys is null, "Ten numbers are a smooth ramp of two keys.");
        PictureKey[] keys = [new(.2f, new(.1f, .2f, .3f, .4f)), new(.9f, new(.5f, .6f, .7f, .8f))];
        Same(node, [new(op.Id, PictureKind.ColorRamp, [0], new float[12]) { Variant = 1, Keys = keys }], "The program of a ramp of two keys");
        // Start may be the upper end. It stays that, so its pins keep their meaning.
        var turned = op with { Values = [.1f, .2f, .3f, .4f, .5f, .6f, .7f, .8f, .9f, .2f, 0, 0] };
        Require(PictureColorRamp.Read(turned)[0] == new PictureColorKey(.2f, .5f, .6f, .7f, .8f), "Keys are in the order of their positions.");
        Require(PictureColorRamp.Write(turned, PictureColorRamp.Read(turned), 0).Values.SequenceEqual(turned.Values), "A turned ramp stays turned.");
    }

    private static void ManyKeys()
    {
        var keys = Enumerable.Range(0, 300).Select(at => new PictureColorKey(at / 299f, at % 7 / 7f, at % 3, .25f, at % 2)).ToArray();
        for (var mode = 0; mode < 3; ++mode)
        {
            var node = Texture(PictureColorRamp.Write(Op(Ramp, [0]), keys, mode));
            var read = Read(Saved(node)).Operations[0];
            Require(PictureColorRamp.Read(read).SequenceEqual(keys) && read.Mode == mode, "300 keys survive a file.");
            Same(node, [new(read.Id, PictureKind.ColorRamp, [0], new float[12]) { Variant = mode switch { 0 => 1, 1 => 0, _ => 2 }, Keys = [.. keys.Select(Key)] }], $"300 keys, mode {mode}");
        }
        var back = PictureColorRamp.Write(PictureColorRamp.Write(Op(Ramp, [0]), keys, 0), [keys[0], keys[^1]], 0);
        Require(back.Keys is null && Image(Texture(back), Ramp).Parameters!.Count == 10, "Back at two keys, the file is as before.");
    }

    private static PictureKey Key(PictureColorKey key) => new(key.Position, new(key.Red, key.Green, key.Blue, key.Alpha));

    private static void WiredRamp()
    {
        var op = PictureColorRamp.Write(Op(Ramp, [0]), [new(.2f, 0, 0, 0, 0), new(.5f, 1, 0, 0, 1), new(1, 1, 1, 1, 1)], 1);
        // The colour of an end key is wired: its row is written, and the keys stay as they are.
        var colour = Compile(op, block: 0);
        Require(colour.Steps.Length == 1 && colour.Bindings is [var first] && first.Lanes.SequenceEqual([0, 1, 2, 3]) &&
            colour.Constants[first.Row] == new PixelRow(0, 0, 0, 0), "A wire writes the colour of the first key.");
        // The place of an end key is wired: the keys between keep their share of the way.
        var place = Compile(op, block: 2);
        Require(place.Bindings.Length > 0 && place.Steps[^1] is { Kind: PixelStepKind.ColorRamp } last && place.Constants[last.Table] == new PixelRow(3, 0, 0, 0) &&
            place.Constants[last.Table + 1] is { X: 0, Z: 1 } row && Math.Abs(row.Y - .375f) < 1e-6f, "The key between stays at 3/8 of the way.");
        Require(Compile(op with { Keys = null, Mode = 0 }, block: 2).Steps.Any(step => step.Kind == PixelStepKind.Smoothstep), "A wired ramp of two keys is what it was.");
    }

    private static PixelProgram Compile(ProceduralPixelOperation op, int block)
    {
        var node = Texture(op);
        var wire = new GraphConnectionSnapshot(Guid.NewGuid(), node.Id, ProceduralResourceSchema.Port(op.Id, block), "value");
        return PixelProgramCompiler.Compile("ProceduralTexture", Read(node), node, new[] { wire }.ToLookup(edge => edge.TargetNodeId));
    }

    private static void Curves()
    {
        var fresh = Op(Curve, [0]);
        Require(fresh.Curve!.Evaluate(.25) == .25 && fresh.Mode == 0, "A new Curve changes nothing.");
        // More keys than an F-Curve node of the GPU has, a hard step, and numbers outside 0 to 1.
        var curve = new GpuCurveData { Keys = [.. Enumerable.Range(0, 200).Select(at => new GpuCurveKey(at / 199d, at % 5 - 1, .5, .5, at % 3))] };
        foreach (var repeat in new[] { false, true })
        {
            var node = Saved(Texture(fresh with { Curve = curve, Mode = repeat ? 1 : 0 }));
            var read = Read(node).Operations[0];
            Require(read.Mode == (repeat ? 1 : 0) && read.Curve!.Keys.Count == 200 && Enumerable.Range(0, 101).All(at => Math.Abs(read.Curve.Evaluate(at / 100d) - curve.Evaluate(at / 100d)) < 1e-9), "200 keys survive a file.");
            Same(node, [new(read.Id, PictureKind.Curve, [0], new float[12]) { Variant = repeat ? 1 : 0, Curve = read.Curve!.TableOver(0, 1) }], "A curve of 200 keys");
        }
        // Keys that do not reach the ends: the table still goes from 0 to 1.
        var middle = new GpuCurveData { Keys = [new(.4, 2), new(.6, 3)] }.TableOver(0, 1);
        Require(middle.TimeMin == 0 && middle.Lookup(0) == 2 && middle.Lookup(1) == 3 && middle.Samples == GpuCurveTable.DefaultSamples && middle.Bits == 16, "The input goes from 0 to 1, not from key to key.");
    }

    private static void Displaces()
    {
        ProceduralPixelOperation[] sources = [Op(5, [0], .5f, .5f, 2), Op(8, [0], 4, 4), Op(4, [0], 0, 1)];
        foreach (var vector in new[] { false, true })
            foreach (var mask in new[] { 0u, 3u })
            {
                var move = Op(Displace, [1, 2, mask], .35f, 90) with { Mode = vector ? 1 : 0 };
                var node = Saved(Texture([.. sources, move]));
                var read = Read(node).Operations[3];
                Require((read.InputA, read.InputB, read.InputC, read.Mode) == (1, 2, mask, vector ? 1 : 0) && read.Values[2] == .5f, "Displace keeps its three wires and how it reads the map.");
                Same(node, [New(PictureKind.Radial, [0], .5f, .5f, 2), New(PictureKind.Checker, [0], 4, 4), New(PictureKind.Linear, [0], 0, 1),
                    New(PictureKind.Displace, [1, 2, (int)mask], .35f, 90, .5f) with { Variant = vector ? 1 : 0 }], $"Displace, vector {vector}, mask {mask}");
            }
        static PictureNode New(PictureKind kind, int[] inputs, params float[] values)
        {
            Array.Resize(ref values, 12);
            return new(Guid.NewGuid(), kind, inputs, values);
        }
        var strength = Compile(Op(Displace, [0, 0, 0], .35f, 90), block: 0);
        Require(strength.Bindings is [{ X: 0, Y: 1, Z: -1, W: -1 }], "Strength and Direction can be wired; the middle of the map cannot.");
    }

    private static void Refusals()
    {
        var node = Texture(Op(Curve, [0]));
        GraphNodeSnapshot With(string id, string type, object value) => node with
        {
            ChildGraph = node.ChildGraph! with
            {
                Nodes = [.. node.ChildGraph!.Nodes.Select(item => item.Kind.Value == "ImageCurve"
                    ? item with { Parameters = [.. item.Parameters!.Where(old => old.Id != id), new(id, type, JsonSerializer.SerializeToElement(value))] } : item)]
            }
        };
        Refused(() => Read(With("outside", "string", "bounce")), "bounce");
        Refused(() => Read(With("curve", "curve", Array.Empty<object>())), "Curve");
        Require(!ColorKeysParameter.IsValid(JsonSerializer.SerializeToElement(new[] { new { position = .5, color = new[] { 1, 1, 1 } } })) &&
            ColorKeysParameter.IsValid(JsonSerializer.SerializeToElement(new[] { new { position = .5, color = new[] { 1, 1, 1, 1 } } })), "A key has a position and four numbers.");
    }

    private static void Flames(string? folder)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        foreach (var (name, recipe) in new[] { ("Dark flame, soft", TestGraphs.Picture("DarkFlame", "Flame picture")), ("Dark flame, toon", TestGraphs.Picture("ToonFlame", "Flame picture")) })
        {
            var made = graph.CreateNode(new("ProceduralTexture"), 0, graph.Nodes.Count * 300);
            graph.RenameNode(made, name);
            graph.ApplyProceduralRecipe(graph.GetNode(made.Id), recipe);
            var node = graph.CreateSnapshot().Nodes.Single(item => item.Id == made.Id);
            GraphValidator.ValidateDocument(new GraphSnapshot([Saved(node)], []));
            Require(ProceduralResourceSchema.Encode(Read(Saved(node))) == ProceduralResourceSchema.Encode(recipe), name + " survives a file.");
            Require(node.ChildGraph!.Nodes.All(item => NodeAvailability.IsUsable(GraphNodeDefinition.Find(item.Kind)!, NodePlace.ProceduralTexture)), name + " has only nodes that a user can add.");
            var program = PixelProgramCompiler.Compile("ProceduralTexture", recipe, node, NoWires);
            Require(program.Cost is { Noises: 5, CanBecomeTexture: true } && program.Registers <= 8, $"{name}: {program.Cost.Noises} noises, {program.Registers} registers.");
            if (folder is null) continue;
            Directory.CreateDirectory(folder);
            File.WriteAllBytes(Path.Combine(folder, name.EndsWith("soft", StringComparison.Ordinal) ? "soft.pfx" : "toon.pfx"), program.Encode("ProceduralTexture", recipe));
        }
        if (folder is null) return;
        using var project = new MemoryStream(); // a file would finish on this thread, which waits here
        new ProjectFileService().SaveAsync(project, graph).GetAwaiter().GetResult();
        File.WriteAllBytes(Path.Combine(folder, "DarkFlame.lfxproj"), project.ToArray());
    }

    private static void Card(string? picture)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), TestGraphs.Picture("DarkFlame", "Flame picture"));
        ProceduralPixelOperation Now(uint kind) => ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single()).Operations.First(op => op.Kind == kind);
        var workspace = new ProceduralWorkspaceView();
        Show(workspace, window =>
        {
            workspace.Open(graph, id);
            void Select(uint kind) { workspace.SelectStage(Now(kind).Id); Pump(window); }
            void Save(string name) { if (picture is not null) Capture(window, $"{picture}-{name}.png"); }
            T Find<T>(string? name = null) where T : Control => workspace.GetVisualDescendants().OfType<T>().First(item => name is null || item.Name == name);

            Select(Ramp);
            var editor = Find<PictureNodeEditor>();
            var before = PictureColorRamp.Read(Now(Ramp));
            Require(before.Length == 9, "The flame has nine keys.");
            Save("ramp");
            editor.SelectedKey = 2;
            Find<Button>("RampAdd").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            Require(PictureColorRamp.Read(Now(Ramp)).Length == before.Length + 1 && ReferenceEquals(editor, Find<PictureNodeEditor>()) && editor.SelectedKey == 3, "The card adds a key and keeps its control and the new key selected.");
            Find<ComboBox>("RampInterpolation").SelectedIndex = (int)ColorRampInterpolation.Step;
            Pump(window);
            Require(Now(Ramp).Mode == 2, "The card sets Step.");
            Require(graph.History.Undo() && graph.History.Undo(), "Two edits are two undo steps.");
            Pump(window);
            Require(PictureColorRamp.Read(Now(Ramp)).SequenceEqual(before) && Now(Ramp).Mode == 0 && Find<ComboBox>("RampInterpolation").SelectedIndex == (int)ColorRampInterpolation.Smooth,
                "Undo brings the ramp back, in the card too.");
            // The first and last key as numbers, with their pins.
            Find<Expander>("RampEnds").IsExpanded = true;
            Pump(window);
            Require(Find<Expander>("RampEnds").GetVisualDescendants().OfType<TextBox>().Count() == 10, "Ten numbers stand under the ramp.");

            Select(Curve);
            Save("curve");
            var modes = Find<CurveKeysEditor>().GetVisualDescendants().OfType<ComboBox>().Single().ItemsSource!.Cast<string>();
            Require(modes.SequenceEqual(new[] { "Cubic", "Linear", "Constant" }.Select(mode => LocalizationService.Shared.Get("Editor.Option." + mode))), "A key's modes are in the user's language.");
            Find<ComboBox>("CurveOutside").SelectedIndex = 1;
            Pump(window);
            Require(Now(Curve).Mode == 1 && graph.History.Undo() && Now(Curve).Mode == 0, "The card of a Curve sets Repeat in one undo step.");

            Select(Displace);
            Save("displace");
            var words = workspace.GetVisualDescendants().OfType<StackPanel>().Single(panel => panel.Name == "NodeInspector").GetVisualDescendants().OfType<TextBlock>().Select(block => block.Text).ToArray();
            foreach (var key in new[] { "Picture", "Map", "Mask", "ReadMapAs", "Parameter.Strength", "Parameter.Direction" })
                Require(words.Contains(LocalizationService.Shared.Get("Procedural." + key)), $"The card of Displace shows {key}.");
        });
    }

    // Stage F: 16 to 8,192 pixels a side, with the memory that a size costs, and no number of nodes that is too many.
    private static void Sizes(string? picture)
    {
        Require(ProceduralResourceSchema.MemoryText(ProceduralResourceSchema.TextureBytes(256)) == "512 KiB" &&
            ProceduralResourceSchema.MemoryText(ProceduralResourceSchema.TextureBytes(8192)) == "512 MiB", "The memory of a size.");
        foreach (var size in new[] { 8, 300, 16384 })
            Refused(() => ProceduralResourceSchema.Validate(new() { Resolution = size, Operations = [Op(5, [0])], OutputRegister = 1 }, "ProceduralTexture"),
                $"it is {size}. [limit procedural-texture-size: real constraint]");
        var many = Enumerable.Range(0, 300).Select(at => Op(23, [(uint)at], 1.01f)).ToArray();
        var program = PixelProgramCompiler.Compile("ProceduralTexture", Read(Saved(Texture(many))), Texture(many), NoWires);
        Require(program.Steps.Length is >= 300 and < 1000, "300 nodes in a row are a program: " + program.Steps.Length);

        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), TestGraphs.Picture("ToonFlame", "Flame picture"));
        var workspace = new ProceduralWorkspaceView();
        Show(workspace, window =>
        {
            workspace.Open(graph, id);
            Pump(window);
            var inspector = workspace.GetVisualDescendants().OfType<StackPanel>().Single(panel => panel.Name == "NodeInspector");
            var sizes = inspector.GetVisualDescendants().OfType<ComboBox>().First();
            Require(sizes.ItemsSource!.Cast<string>().First() == "16 · 2 KiB" && sizes.ItemsSource!.Cast<string>().Last() == "8192 · 512 MiB", "Each size stands with its memory.");
            sizes.SelectedIndex = sizes.ItemCount - 1;
            Pump(window);
            Require(ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single()).Resolution == 8192, "8192 can be chosen.");
            Require(workspace.GetVisualDescendants().OfType<TextBlock>().Single(text => text.Name == "TextureMemory").Text!.Contains("512 MiB", StringComparison.Ordinal), "The Inspector says what 8192 costs.");
            if (picture is not null) Capture(window, picture + ".png");
            Require(graph.History.Undo() && ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single()).Resolution == 512, "The size is one undo step.");
        });
    }

    // Nodes: the Inspector shows a node's parameters one below the other, and the ramp's control edits several at once.
    private static void Inspector(string? picture)
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        graph.ApplyProceduralRecipe(graph.GetNode(id), TestGraphs.Picture("ToonFlame", "Flame picture"));
        graph.OpenCardDisplay(graph.GetNode(id), true);
        var node = graph.Nodes.Single(item => item.Definition.Kind.Value == "ImageColorRamp");
        graph.SelectNode(node);
        ProceduralPixelOperation Now() => ProceduralPixelGraph.ReadOperation(graph.CreateCurrentSnapshot().Nodes.Single(item => item.Id == node.Id));
        var host = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new(graph)) };
        Show(host, window =>
        {
            Pump(window);
            if (picture is not null) Capture(window, picture + "-ramp.png");
            var editor = host.GetVisualDescendants().OfType<PictureNodeEditor>().Single();
            Require(PictureColorRamp.Read(Now()).Length == 10, "Toon has ten keys.");
            Require(host.GetVisualDescendants().OfType<ComboBox>().Count(box => box.Name == "RampInterpolation") == 1 &&
                node.InlineParameters.All(parameter => parameter.Id != "between"), "The Inspector shows the choice between keys once.");
            editor.SelectedKey = 9;
            host.GetVisualDescendants().OfType<Button>().Single(button => button.Name == "RampRemove").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            Pump(window);
            var keys = PictureColorRamp.Read(Now());
            Require(keys.Length == 9 && Now().Values[9] == keys[^1].Position, "Without the last key, the one before is the end.");
            Require(graph.History.Undo() && PictureColorRamp.Read(Now()).Length == 10, "It is one undo step.");
            Pump(window);
            editor = host.GetVisualDescendants().OfType<PictureNodeEditor>().Single();
            editor.SelectedKey = 9;
            Require(editor.SelectedKey == 9, "The control follows Undo.");
        }, 420, 700);
    }

    private static void Show(Control control, Action<Window> check, int width = 1100, int height = 860)
    {
        var window = new Window { Content = control, Width = width, Height = height, ShowActivated = false };
        window.Show();
        try { check(window); }
        finally { window.Close(); }
    }

    private static void Pump(Window window)
    {
        window.UpdateLayout();
        Dispatcher.UIThread.RunJobs();
        window.UpdateLayout();
    }

    private static void Capture(Window window, string path)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        using var bitmap = new RenderTargetBitmap(new PixelSize((int)window.Bounds.Width, (int)window.Bounds.Height));
        bitmap.Render(window);
        bitmap.Save(path, PngBitmapEncoderOptions.Default);
    }

    private static ProceduralPixelOperation Op(uint kind, uint[] inputs, params float[] values)
    {
        var op = ProceduralResourceSchema.CreatePixel(kind, 0);
        values.CopyTo(op.Values, 0);
        for (var input = 0; input < inputs.Length; ++input) op = ProceduralResourceSchema.WithPixelInput(op, input, inputs[input]);
        return op;
    }

    private static GraphNodeSnapshot Texture(params ProceduralPixelOperation[] operations)
    {
        var node = new GraphNodeSnapshot(Guid.NewGuid(), new GraphNodeKind("ProceduralTexture"), "Texture", 0, 0, "", default);
        return ProceduralPixelGraph.WithRecipe(node, new ProceduralRecipe { Operations = operations, OutputRegister = (uint)operations.Length });
    }

    private static GraphNodeSnapshot Image(GraphNodeSnapshot owner, uint kind) => owner.ChildGraph!.Nodes.First(node => ProceduralPixelGraph.Operator(node.Kind) == kind);
    private static GraphNodeSnapshot Saved(GraphNodeSnapshot node) => JsonSerializer.Deserialize<GraphNodeSnapshot>(JsonSerializer.Serialize(node))!;
    private static ProceduralRecipe Read(GraphNodeSnapshot node) => ProceduralResourceSchema.ReadEffective(node);

    // The program of a texture is the one of these nodes, byte for byte.
    private static void Same(GraphNodeSnapshot texture, PictureNode[] nodes, string what)
    {
        var recipe = Read(texture);
        var made = PixelProgramCompiler.Compile("ProceduralTexture", recipe, texture, NoWires).Encode("ProceduralTexture", recipe);
        Require(made.AsSpan().SequenceEqual(PixelProgramCompiler.Compile(nodes, nodes.Length).Encode("ProceduralTexture", recipe)), what + " is another program.");
    }

    private static void Refused(Action read, string part)
    {
        try { read(); }
        catch (InvalidDataException error) when (error.Message.Contains(part, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"Picture nodes: expected a refusal with '{part}'.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Picture nodes: " + message);
    }
}
