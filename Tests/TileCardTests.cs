using System.Text.Json;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Media.Imaging;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Procedural;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;
using LiberaFx.Views.Procedural;
using static NoiseCardTests;

/// <summary>#348: the Tiles, Shape and Polar UV nodes: what their outputs mean, what tiles, the wires from each output, and the cards. A folder gets the pictures.</summary>
internal static class TileCardTests
{
    private const uint Tiles = ProceduralResourceSchema.TilesKind, Shape = ProceduralResourceSchema.ShapeKind, Polar = ProceduralResourceSchema.PolarUvKind;
    private static readonly string[] Kinds = ProceduralResourceSchema.PixelMode(Tiles)!.Value.Names;

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    public static void Run(string? captureDirectory)
    {
        TestEnvironment.NativeLibrary();
        Card();
        Outputs();
        Sphere();
        Shapes();
        TileCellFixture.Check();
        for (var kind = 0; kind < Kinds.Length; ++kind) SpawnableGroupPackage.Compile(TileCellFixture.Create(kind));
        Wires();
        Screen();
        Canvas();
        foreach (var (name, recipe) in Examples())
        {
            ProceduralResourceSchema.Validate(recipe, "ProceduralTexture");
            var pixels = NoiseKindPictures.Render(recipe, 64).Pixels;
            var bright = Enumerable.Range(0, 4096).Select(i => pixels[i * 4] + pixels[i * 4 + 1] + pixels[i * 4 + 2]).ToArray();
            Require(bright.Max() - bright.Min() > 250, name + " has contrast");
        }
        if (captureDirectory is not null) Capture(captureDirectory);
        Console.WriteLine("Tile card checks passed.");
    }

    private static ProceduralPixelOperation Node(uint kind, uint input = 0, int mode = 0, params (int Index, float Value)[] set) =>
        With(ProceduralResourceSchema.CreatePixel(kind, input) with { Mode = mode }, set);

    private static void Card()
    {
        foreach (var kind in new[] { Tiles, Shape })
        {
            var (parameter, names) = ProceduralResourceSchema.PixelMode(kind)!.Value;
            var definition = GraphNodeDefinition.Find(new("Image" + ProceduralResourceSchema.PixelNames[kind]))!;
            // The conditions of the node file and the rule that the stack and the pins use are one.
            for (var mode = 0; mode < names.Length; ++mode)
                foreach (var stretch in new[] { false, true })
                    for (var index = 0; index < 12; ++index)
                    {
                        if (ProceduralResourceSchema.PixelParameterName((int)kind, index) is not { } name) continue;
                        var value = definition.Parameters.Single(item => item.Id == ProceduralGraph.ParameterId(name));
                        bool Met(string id) => definition.Parameters.Single(item => item.Id == id).EnabledWhen is not { } when ||
                            when.IsMet(JsonSerializer.SerializeToElement<object>(when.Parameter == parameter ? names[mode] : stretch)) && (when.Parameter == parameter || Met(when.Parameter));
                        var met = Met(value.Id);
                        Require(met == PictureCards.Uses(Node(kind, 0, mode) with { Stretch = stretch }, index), $"{names[mode]} and {name}");
                    }
        }
        string[] Notes(ProceduralPixelOperation op) => PictureCards.Notes(op, 256).Select(note => string.Join(" ", note.Numbers.Prepend(note.Key))).ToArray();
        Require(Notes(Node(Tiles)).SequenceEqual(["TileNote.Rows 8 10"]) && Notes(Node(Tiles, 0, TileCard.Bricks)).SequenceEqual(["TileNote.Rows 8 16"]) &&
            Notes(Node(Tiles, 0, TileCard.Rhombuses)).SequenceEqual(["TileNote.Rows 8 5"]), "the rows that follow are told");
        Require(Notes(Node(Tiles, 0, 0, (1, 7)) with { Stretch = true }).SequenceEqual(["TileNote.Rows 8 8"]) && Notes(Node(Tiles, 0, 0, (1, 6)) with { Stretch = true }).Length == 0,
            "with Stretch only an odd number of rows is told");
        var saved = Node(Tiles, 0, TileCard.Bricks, (0, 5), (1, 6), (2, .25f), (3, 1), (4, .2f), (5, .1f)) with { Stretch = true, Seed = 9 };
        var read = ProceduralResourceSchema.ReadEffective(Material(saved)).Operations[0];
        Require(read.Mode == TileCard.Bricks && read is { Stretch: true, Seed: 9 } && read.Values.SequenceEqual(saved.Values), "tiles come back as they were saved");
    }

    // What an output shows at a place.
    private static float[] Seen(ProceduralPixelOperation op, int output, float u, float v) => At(Material([op], PixelSource.Of(1, output)), u, v);

    private static void Outputs()
    {
        for (var mode = 0; mode < TileCard.Sphere; ++mode)
            foreach (var (across, up, turned) in new[] { (1f, 2f, 0f), (4, 4, 0), (5, 6, 1), (3, 7, 0) })
            {
                var name = $"{Kinds[mode]} {across} x {up}{(turned > 0 ? " turned" : "")}";
                var op = Node(Tiles, 0, mode, (0, across), (1, up), (3, turned)) with { Stretch = up != across };
                var (inRow, rows) = TileCard.Drawn(mode, across, up, op.Stretch);
                var (repeat, height) = (turned > 0 ? (rows, inRow) : (inRow, rows), TileCard.Form(mode).Height);
                var shown = Enumerable.Range(0, 5).Select(output => Material([op], PixelSource.Of(1, output))).ToArray();
                var values = new Dictionary<(int, int), float>();
                for (var i = 0; i < 24; ++i)
                {
                    var along = (i + .5f) / 32;
                    for (var output = 0; output < 3; ++output)
                        Require(At(shown[output], 0, along).Zip(At(shown[output], 1, along)).Concat(At(shown[output], along, 0).Zip(At(shown[output], along, 1)))
                            .All(pair => output == TileCard.CellValue ? pair.First == pair.Second : Math.Abs(pair.First - pair.Second) < 1e-3f), $"{name} has a seam in output {output} at {along}");
                    var (u, v) = (along * 1.31f % 1, (i * 7 % 24 + .37f) / 24);
                    var all = shown.Select(material => At(material, u, v)).ToArray();
                    Require(all.Take(3).All(value => value.Distinct().Count() == 1 && value[0] is >= 0 and <= 1), name + " has the same number, 0 to 1, in the colours and in alpha");
                    var (center, place) = (all[TileCard.Center], all[TileCard.CellUv]);
                    // In the middle of its tile the distance is 1, and the value is the tile's.
                    Require(Math.Abs(At(shown[TileCard.Distance], center[0], center[1])[0] - 1) < 2e-3f && At(shown[TileCard.CellValue], center[0], center[1])[0] == all[TileCard.CellValue][0], name + ": Center is the middle");
                    Require(Math.Abs((u - center[0]) * repeat.Item1 * (turned > 0 ? height : 1) + .5f - place[0]) < 1e-3f &&
                        Math.Abs((v - center[1]) * repeat.Item2 * (turned > 0 ? 1 : height) + .5f - place[1]) < 1e-3f, $"{name}: Cell UV counts from the Center: at {u}, {v} the Center is {center[0]}, {center[1]} and the place {place[0]}, {place[1]}");
                    // A triangle's middle for Distance is not half way up, the others fill 0 to 1.
                    Require(mode == TileCard.Triangles || place.Take(2).All(value => value is > -1e-3f and < 1.001f), $"{name}: Cell UV is 0 to 1: {place[0]}, {place[1]}");
                    // The same tile in the next picture has the same value.
                    var key = ((int)MathF.Round((center[0] + 1) % 1 * 4096) % 4096, (int)MathF.Round((center[1] + 1) % 1 * 4096) % 4096);
                    Require(!values.TryGetValue(key, out var before) || before == all[TileCard.CellValue][0], name + " has one value for each tile");
                    values[key] = all[TileCard.CellValue][0];
                }
                Require(across < 4 || values.Values.Distinct().Count() > 5, name + " has different values");
            }
        // Cell UV is a UV: blue is 0 and alpha is 1, also when the UV comes from a picture with more in it than two numbers.
        var picture = Node(1, 0, 0, (0, .3f), (1, .6f), (2, .7f), (3, .4f));
        var kinds = Kinds.Select((_, mode) => (Name: Kinds[mode], Op: Node(Tiles, 1, mode), Output: TileCard.CellUv))
            .Concat(ProceduralResourceSchema.PixelMode(ProceduralResourceSchema.NoiseKind)!.Value.Names.Select((noise, mode) => (noise, Node(ProceduralResourceSchema.NoiseKind, 1, mode) with { Seed = 123456789 }, 3)));
        foreach (var (name, op, output) in kinds)
        {
            var place = At(Material([picture, op], PixelSource.Of(2, output)), .1f, .2f);
            Require(place[2] == 0 && place[3] == 1, $"{name}: Cell UV has {place[2]} in blue and {place[3]} in alpha");
        }
        // The line is one rule for all: as far as Line width in the unit of Distance.
        for (var mode = 0; mode < Kinds.Length; ++mode)
        {
            var op = Node(Tiles, 0, mode, (0, 2), (4, .3f), (5, 0));
            for (var i = 0; i < 200; ++i)
            {
                var (u, v) = (i * .618034f % 1, i * .754878f % 1);
                var (line, distance) = (Seen(op, 0, u, v)[0], Seen(op, 1, u, v)[0]);
                if (Math.Abs(distance - .3f) > .08f) Require(line > .5f == distance < .3f, $"{Kinds[mode]}: line {line} at distance {distance}");
            }
        }
        bool Differs(params ProceduralPixelOperation[] others) => Enumerable.Range(0, 16).Any(i => !At(Material([Node(Tiles)], PixelSource.Of(1, 2)), i / 16f, .4f)
            .SequenceEqual(At(Material(others, PixelSource.Of((uint)others.Length, 2)), i / 16f, .4f)));
        ProceduralPixelOperation Number(float value) => Node(1, 0, 0, (0, value), (1, 0), (2, 0), (3, 1));
        Require(Differs(Node(Tiles) with { Seed = 77 }) && !Differs(Number(0), Node(Tiles) with { InputB = 1 }) && Differs(Number(.37f), Node(Tiles) with { InputB = 1 }), "the values follow the seed and the Seed input");
    }

    // The Sphere of a Procedural Model, which the native test measures; here what the nodes make of it.
    private static void Sphere()
    {
        static (double X, double Y, double Z) Direction(float u, float v) => (Math.Sin(Math.PI * v) * Math.Cos(2 * Math.PI * u), -Math.Cos(Math.PI * v), Math.Sin(Math.PI * v) * Math.Sin(2 * Math.PI * u));
        static double Angle(float[] a, float u, float v)
        {
            var (p, q) = (Direction(a[0], a[1]), Direction(u, v));
            return Math.Acos(Math.Clamp(p.X * q.X + p.Y * q.Y + p.Z * q.Z, -1, 1)) / Math.PI;
        }
        var op = Node(Tiles, 0, TileCard.Sphere, (0, 15));
        Require(PictureCards.Notes(op, 256).Select(note => string.Join(" ", note.Numbers.Prepend(note.Key))).SequenceEqual(["TileNote.Sphere 15 92"]), "the number of tiles on the sphere is told");
        Require(ProceduralResourceSchema.ReadEffective(Material(op)).Operations[0].Mode == TileCard.Sphere, "the kind comes back as it was saved");
        for (var i = 0; i < 60; ++i)
        {
            var (u, v) = ((i * .618034f + .01f) % 1, (i * .754878f + .013f) % 1);
            var (center, value, place) = (Seen(op, TileCard.Center, u, v), Seen(op, TileCard.CellValue, u, v), Seen(op, TileCard.CellUv, u, v));
            Require(center[0] is >= -.5f and <= 1.5f && center[1] is >= 0 and <= 1 && Seen(op, TileCard.CellValue, center[0], center[1])[0] == value[0], $"the Center at {u}, {v} is in the same tile");
            Require(Seen(op, TileCard.Distance, center[0], center[1])[0] > .99f, "the distance is 1 in the middle");
            // Cell UV counts along the surface: half a tile is .5, and a corner of a tile a little more.
            var away = Math.Sqrt(Math.Pow(place[0] - .5, 2) + Math.Pow(place[1] - .5, 2));
            Require(Math.Abs(away - Angle(center, u, v) * Math.PI / (TileCard.SphereEdge / 3)) < .01 && away < .72, $"Cell UV at {u}, {v} is {away} from the middle");
            Require(Seen(op, 0, 0, v)[0] == Seen(op, 0, 1, v)[0] || Math.Abs(Seen(op, 1, 0, v)[0] - Seen(op, 1, 1, v)[0]) < 1e-3f, "no seam where the turn ends");
            var polar = At(Material([op, Node(Polar, PixelSource.Of(1, TileCard.Center), 1, (0, .3f), (1, .7f), (2, 1))], PixelSource.Of(2, 2)), u, v);
            Require(Math.Abs(polar[0] - Angle(center, .3f, .7f)) < 2e-3, "Polar UV on a sphere measures along the surface, from a tile's Center too");
        }
        // A wired centre is the same as the numbers, on both surfaces.
        for (var surface = 0; surface < 2; ++surface)
        {
            var numbers = Material([Node(Polar, 0, surface, (0, .3f), (1, .7f), (2, 1.5f), (3, 40))], 1);
            var input = Material([Node(1, 0, 0, (0, .3f), (1, .7f), (2, 0), (3, 1)), Node(Polar, 0, surface, (0, 0), (1, 0), (2, 1.5f), (3, 40)) with { InputB = 1 }], 2);
            Require(At(numbers, .2f, .4f).SequenceEqual(At(input, .2f, .4f)) && At(numbers, .8f, .1f).SequenceEqual(At(input, .8f, .1f)), "a wired Center takes the place of the numbers");
        }
    }

    private static void Shapes()
    {
        for (var corners = 3; corners <= 12; ++corners)
        {
            // One rule: a flat side below, whatever the number. The lowest points of the shape are as low to the left and right of the middle as below it.
            var polygon = Node(Shape, 0, TileCard.Polygon, (4, corners));
            var side = .4f * MathF.Cos(MathF.PI / corners);
            foreach (var u in new[] { .47f, .5f, .53f })
                Require(Seen(polygon, TileCard.ShapeDistance, u, .5f + side - .005f)[0] > 0 && Seen(polygon, TileCard.ShapeDistance, u, .5f + side + .005f)[0] < 0, $"{corners} corners stand on a flat side");
            var star = Node(Shape, 0, TileCard.Star, (4, corners));
            Require(Seen(star, TileCard.ShapeDistance, .5f, .11f)[0] > 0 && Seen(star, TileCard.ShapeDistance, .5f, .09f)[0] < 0, $"a star with {corners} tips has one above");
            foreach (var op in new[] { polygon, star })
            {
                Require(Math.Abs(Seen(op, TileCard.ShapeDistance, .5f, .5f)[0] - 1) < 2e-3f, "Distance is 1 in the middle of a shape");
                Require(Seen(op, TileCard.Fill, .5f, .5f)[0] == 1 && Seen(op, TileCard.Fill, .02f, .02f)[0] == 0 && Seen(op, TileCard.Outline, .5f, .5f)[0] == 0, "a shape is filled and its outline is not");
            }
        }
        var (up, right, down) = (Seen(Node(Polar), 0, .5f, .25f), Seen(Node(Polar), 0, .75f, .5f), Seen(Node(Polar), 0, .5f, 1));
        Require(Math.Abs(up[0]) < 1e-4f && Math.Abs(up[1] - .5f) < 1e-4f && Math.Abs(right[0] - .25f) < 1e-4f && Math.Abs(down[0] - .5f) < 1e-4f && Math.Abs(down[1] - 1) < 1e-4f,
            "Polar UV has the turn from above, clockwise, and the distance");
        Require(Seen(Node(Polar), 1, .75f, .5f)[2] == right[0] && Seen(Node(Polar), 2, .5f, 1)[0] == down[1], "Angle and Distance are those of the UV");
        // A pattern with a whole number across has no seam where the turn ends.
        ProceduralPixelOperation[] rays = [Node(Polar), Node(ProceduralResourceSchema.NoiseKind, 1, 2, (0, 6))];
        Require(Math.Abs(At(Material(rays), .49999f, .2f)[0] - At(Material(rays), .50001f, .2f)[0]) < 2e-3f, "rays meet above");
    }

    private static void Wires()
    {
        // Every kind of input can read every output, and a graph keeps which one.
        var wire = PixelSource.Of(1, TileCard.CellValue);
        ProceduralPixelOperation[] operations = [Node(Tiles), Node(Shape, PixelSource.Of(1, TileCard.CellUv)), Node(18, wire) with { InputB = PixelSource.Of(2, TileCard.ShapeDistance) },
            Node(41, wire, 0, (0, PixelSource.Of(1, TileCard.Center))), Node(18, 3) with { InputB = 4 }];
        var recipe = new ProceduralRecipe { Operations = operations, OutputRegister = 5 };
        foreach (var shown in new[] { 5u, wire, PixelSource.Of(2, TileCard.Outline) })
        {
            var read = ProceduralResourceSchema.ReadEffective(Material(operations, shown));
            var at = read.Operations.Select((op, i) => (op.Id, i)).ToDictionary(item => item.Id, item => item.i);
            Require(read.OutputRegister is var output && read.Operations[PixelSource.Row(output) - 1].Id == operations[PixelSource.Row(shown) - 1].Id && PixelSource.Output(output) == PixelSource.Output(shown), "the result keeps its output");
            foreach (var op in operations.Where(op => at.ContainsKey(op.Id)))
                for (var c = 0; c < ProceduralResourceSchema.PixelInputCount(op.Kind); ++c)
                {
                    var (before, after) = (ProceduralResourceSchema.PixelWire(op, c), ProceduralResourceSchema.PixelWire(read.Operations[at[op.Id]], c));
                    Require(PixelSource.Output(before) == PixelSource.Output(after) && (before == 0 ? after == 0 : read.Operations[PixelSource.Row(after) - 1].Id == operations[PixelSource.Row(before) - 1].Id), "a wire keeps its output");
                }
        }
        var twice = PixelProgramCompiler.Compile("ProceduralTexture", new ProceduralRecipe { Operations = operations, OutputRegister = 5 }, Material(operations),
            Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));
        Require(twice.Steps.Count(step => step.Kind == PixelStepKind.Tiles) == 1, "two outputs of the same tiles calculate them once");
        // What the editor names to be made a texture: also behind a wire from a later output.
        ProceduralPixelOperation[] heavy = [Node(ProceduralResourceSchema.NoiseKind, 0, NoiseCard.WorleyF1), Node(16, 0) with { InputB = PixelSource.Of(1, 1) }, Node(ProceduralResourceSchema.NoiseKind, 2, NoiseCard.Fbm, (4, 8))];
        var heavyRecipe = new ProceduralRecipe { Operations = heavy, OutputRegister = PixelSource.Of(3, 1) };
        var none = Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId);
        var cost = PixelProgramCompiler.Compile("ProceduralMaterial", heavyRecipe, Material(heavy), none).Cost;
        Require(PixelProgramCompiler.TextureFor(heavyRecipe, Material(heavy), none, cost)?.Node != heavy[2].Id &&
            PixelProgramCompiler.TooLarge("ProceduralMaterial", heavyRecipe, Material(heavy), none) is null, "the costs follow wires from every output");
        void Refused(ProceduralPixelOperation[] wrong, uint output, string what)
        {
            try { ProceduralResourceSchema.Validate(new ProceduralRecipe { Operations = wrong, OutputRegister = output }, "ProceduralTexture"); }
            catch (Exception error) when (error is InvalidDataException or ArgumentException) { return; }
            throw new InvalidOperationException("Not refused: " + what);
        }
        Refused([Node(Tiles)], PixelSource.Of(1, 5), "an output that Tiles does not have");
        Refused([Node(5)], PixelSource.Of(1, 1), "a second output of a node with one");
        Refused([Node(Shape, 0, 0, (4, 2))], 1, "a shape with two corners");
        // Presets put nodes behind a noise's picture. The numbers of its cells stay the noise's own.
        ProceduralPixelOperation[] cells = [Node(ProceduralResourceSchema.NoiseKind, 0, NoiseCard.WorleyF1), Node(18, 1) with { InputB = PixelSource.Of(1, 1) }];
        foreach (var preset in NoisePresets.Ids)
        {
            var next = NoisePresets.Apply(new ProceduralRecipe { Operations = cells, OutputRegister = 2 }, 0, preset);
            Require(next.Operations[PixelSource.Row(next.Operations[^1].InputB) - 1].Id == cells[0].Id && PixelSource.Output(next.Operations[^1].InputB) == 1, preset + " leaves the cell value where it was");
        }
    }

    private static void Screen()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        ProceduralPixelOperation[] operations = [Node(Tiles), Node(25, 1), Node(Shape)];
        graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = operations, OutputRegister = 2 });
        ProceduralPixelOperation[] Now() => ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single(node => node.Id == id)).Operations;
        var view = new ProceduralWorkspaceView();
        var window = new Window { Content = view, Width = 1100, Height = 1000, ShowActivated = false };
        window.Show();
        try
        {
            view.Open(graph, id);
            view.SelectStage(operations[0].Id);
            Pump(window, () => Find<Image>(view, "CardPicture")?.Source is not null, "the card shows its picture");
            Require(!Labels(view).Contains(T("RowShift")) && !Labels(view).Contains(T("TileRowCount")) && Labels(view).Contains(T("LineWidth")), "hexagons show only their own values");
            Require(Find<TextBlock>(view, "NoiseNotes")?.Text == T("TileNote.Rows", 8, 10), "the card says what it draws");
            Choose(Find<PictureChoiceView>(view, "TilesKind")!, "bricks");
            Pump(window, () => Labels(view).Contains(T("RowShift")) && Now()[0].Mode == TileCard.Bricks, "bricks have a row shift");
            Find<CheckBox>(view, "NoiseStretch")!.IsChecked = true;
            Pump(window, () => Labels(view).Contains(T("TileRowCount")) && Now()[0].Stretch, "Stretch brings the rows");
            view.SelectStage(operations[1].Id);
            var cellValue = T("Output.CellValue");
            Pump(window, () => Inputs().Any(), "an input lists each output of the nodes above");
            var (box, entry) = Inputs().First();
            box.SelectedIndex = entry;
            Pump(window, () => Now()[1].InputA == PixelSource.Of(1, TileCard.CellValue), "an input reads the output that was chosen");
            graph.History.Undo();
            Require(Now()[1].InputA == 1, "one undo brings the first output back");
            view.SelectStage(operations[2].Id);
            Pump(window, () => Find<PictureChoiceView>(view, "ShapeKind") is not null && !Labels(view).Contains(T("Dent")), "a polygon has no inner radius");

            IEnumerable<(ComboBox Box, int Entry)> Inputs() => Avalonia.VisualTree.VisualExtensions.GetVisualDescendants(view).OfType<ComboBox>()
                .Select(item => (item, item.Items.Cast<object?>().ToList().FindIndex(text => text?.ToString()?.EndsWith(" · " + cellValue, StringComparison.Ordinal) == true))).Where(item => item.Item2 >= 0);
        }
        finally { view.CloseWorkspace(); window.Close(); }
    }

    private static void Canvas()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
        ProceduralPixelOperation[] operations = [Node(Tiles), Node(25, PixelSource.Of(1, TileCard.CellValue))];
        graph.ApplyProceduralRecipe(graph.GetNode(id), new ProceduralRecipe { Operations = operations, OutputRegister = 2 });
        graph.OpenCardDisplay(graph.GetNode(id), nodes: true, [operations[0].Id]);
        Require(graph.GetNode(operations[0].Id).OutputPorts.Select(port => port.Id).SequenceEqual(["value", "distance", "cellValue", "center", "cellUv"]), "a node on the canvas has every output");
        Require(graph.CreateSnapshot().Nodes.Single(node => node.Id == id).ChildGraph!.Connections.Single(edge => edge.TargetNodeId == operations[1].Id).SourcePortId == "cellValue", "the wire starts at Cell value");
        var view = new NodePropertiesView { DataContext = new NodePropertiesPaneViewModel(new(graph)) };
        var window = new Window { Content = view, Width = 440, Height = 900, ShowActivated = false };
        window.Show();
        try
        {
            var pane = (NodePropertiesPaneViewModel)view.DataContext!;
            string[] Shown() => pane.VisibleParameters.Select(parameter => parameter.Id).ToArray();
            Pump(window, () => Find<PictureChoiceView>(view, "TilesKind") is not null, "the Inspector has the list of pictures");
            Require(!Shown().Contains("rowShift") && !Shown().Contains("scaleV"), "the Inspector shows what belongs to hexagons");
            Choose(Find<PictureChoiceView>(view, "TilesKind")!, "bricks");
            Pump(window, () => Shown().Contains("rowShift") && Find<TextBlock>(view, "NoiseNotes")?.Text == T("TileNote.Rows", 8, 16), "the values and the note follow the kind");
        }
        finally { window.Close(); }
    }

    /// <summary>Pictures that a few nodes make of the tiles and shapes.</summary>
    internal static IEnumerable<(string Name, ProceduralRecipe Recipe)> Examples()
    {
        const uint line = 1, distance = 1 | TileCard.Distance << 16, cellValue = 1 | TileCard.CellValue << 16, center = 1 | TileCard.Center << 16;
        static ProceduralPixelOperation Grey(float value) => Node(1, 0, 0, (0, value), (1, value), (2, value));
        static ProceduralPixelOperation Both(uint kind, uint a, uint b) => Node(kind, a) with { InputB = b };
        static ProceduralPixelOperation Ramp(uint input, float lower, float upper, params (float At, float Red, float Green, float Blue)[] keys)
        {
            var (first, last) = (keys[0], keys[^1]);
            return Node(27, input, 0, (0, first.Red), (1, first.Green), (2, first.Blue), (3, 1), (4, last.Red), (5, last.Green), (6, last.Blue), (7, 1), (8, lower), (9, upper)) with
                { Keys = [.. keys[1..^1].Select(key => new PictureColorKey(key.At, key.Red, key.Green, key.Blue, 1))] };
        }
        static ProceduralRecipe Of(params ProceduralPixelOperation[] operations) => new() { Operations = operations, OutputRegister = (uint)operations.Length };

        // The wave reads Center, so each tile is lit as a whole.
        yield return ("shield", Of(Node(Tiles, 0, 0, (0, 12), (4, .06f), (5, .25f)), Node(6, center, 0, (0, .62f), (1, .4f), (2, .26f), (3, .03f), (4, .05f)), Grey(.16f), Both(17, 2, 3),
            Grey(.3f), Both(17, line, 5), Both(18, 4, 6), Ramp(7, 0, 1.2f, (0, .005f, .02f, .06f), (.35f, .1f, .35f, .85f), (1, .6f, 1, 1))));
        yield return ("bricks", Of(Node(Tiles, 0, TileCard.Bricks, (0, 5)), Ramp(cellValue, 0, 1, (0, .4f, .22f, .16f), (1, .86f, .47f, .33f)), Node(26, distance, 0, (0, .08f), (1, .3f)), Both(18, 2, 3)));
        yield return ("triangles", Of(Node(Tiles, 0, TileCard.Triangles, (0, 8)), Ramp(cellValue, 0, 1, (0, .05f, .18f, .5f), (.5f, .5f, .35f, .65f), (1, .95f, .6f, .8f)),
            Ramp(distance, 0, 1, (0, .72f, .72f, .72f), (1, 1, 1, 1)), Both(18, 2, 3)));
        // Outside a shape Distance goes on below 0, so a glow is a ramp.
        yield return ("star", Of(Node(Shape, 0, TileCard.Star, (2, .32f), (6, .15f)), Node(26, PixelSource.Of(1, TileCard.ShapeDistance), 0, (0, -1), (1, .2f)),
            Ramp(2, 0, 1, (0, 0, 0, 0), (.55f, .45f, .16f, .02f), (.85f, 1, .62f, .15f), (1, 1, .97f, .75f))));
        // A noise around the turn says how long each spike is.
        yield return ("spikes", Of(Node(Polar), Node(3, 1, 0, (0, 1), (1, 0)), Node(ProceduralResourceSchema.NoiseKind, 2, 2, (0, 28)) with { Seed = 4 }, Node(26, 3, 0, (0, .4f), (1, .8f)),
            Node(26, PixelSource.Of(1, 2), 0, (0, 0), (1, .95f)), Both(19, 4, 5), Node(26, PixelSource.Of(1, 2), 0, (0, 0), (1, .35f)), Node(25, 7), Both(21, 6, 8),
            Ramp(9, 0, .8f, (0, 0, 0, 0), (.35f, .9f, .4f, .08f), (.7f, 1, .8f, .35f), (1, 1, 1, .95f))));
    }

    private static void Capture(string directory)
    {
        Directory.CreateDirectory(directory);
        foreach (var kind in new[] { Tiles, Shape })
            foreach (var id in PictureCards.Choices(kind)!.Value.Ids)
                File.WriteAllBytes(Path.Combine(directory, $"kind-{id}.png"), ProceduralPictureFile.ToPng(NoiseKindPictures.Render(kind, id, 192)));
        foreach (var (name, recipe) in Examples())
            File.WriteAllBytes(Path.Combine(directory, $"example-{name}.png"), ProceduralPictureFile.ToPng(NoiseKindPictures.Render(recipe, 512)));
        void Save(Control visual, string name)
        {
            using var bitmap = new RenderTargetBitmap(new PixelSize((int)visual.Bounds.Width * 2, (int)visual.Bounds.Height * 2), new Vector(192, 192));
            bitmap.Render(visual);
            bitmap.Save(Path.Combine(directory, name + ".png"), PngBitmapEncoderOptions.Default);
        }
        var appearance = new ThemeSettingsService();
        appearance.Apply(appearance.Current with { ColorScheme = ThemeSettingsService.SmokyQuartz });
        var text = LocalizationService.Shared;
        var (language, nodeLanguage) = (text.SelectedLanguage, text.SelectedNodeLanguage);
        try
        {
            foreach (var shown in new[] { "en", "ja" })
            {
                text.SelectedLanguage = text.Languages.Single(item => item.Id == shown);
                text.SelectedNodeLanguage = text.Languages.Single(item => item.Id == shown);
                var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
                var id = graph.CreateNode(new("ProceduralTexture"), 0, 0).Id;
                var recipe = Examples().First().Recipe;
                graph.ApplyProceduralRecipe(graph.GetNode(id), recipe);
                var view = new ProceduralWorkspaceView();
                var window = new Window { Content = view, Width = 1000, Height = 1500, ShowActivated = false };
                window.Show();
                try
                {
                    view.Open(graph, id);
                    foreach (var (stage, name) in new[] { (0, "card-"), (1, "input-") })
                    {
                        view.SelectStage(recipe.Operations[stage].Id);
                        var settled = DateTime.UtcNow.AddSeconds(1.5);
                        Pump(window, () => DateTime.UtcNow > settled, "settle");
                        Save(view, name + shown);
                    }
                }
                finally { view.CloseWorkspace(); window.Close(); }
            }
        }
        finally { (text.SelectedLanguage, text.SelectedNodeLanguage) = (language, nodeLanguage); }
    }
}
