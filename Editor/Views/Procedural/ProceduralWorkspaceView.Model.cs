using System.Globalization;
using Avalonia.Controls;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;
using LiberaFx.Views.Controls;

namespace LiberaFx.Views.Procedural;

// #192: the stack of a Procedural Model. Its cards are the rows of the geometry graph, and every edit is one of the graph
// (GeometryGraphEdits): branches and the nodes that the stack does not show stay as they are.
public sealed partial class ProceduralWorkspaceView
{
    private static readonly string[] GeometryChoices = [.. ProceduralResourceSchema.ModifierNames, "Merge", "CopyToPoints", "Part", "KeepPart"];

    private int StageCount(ProceduralRecipe r) => Model ? _rows.Count - 1 : r.Operations.Length;
    private Guid StageId(ProceduralRecipe r, int index) => Model ? _rows[index + 1].Id : r.Operations[index].Id;

    private static string KindKey(GeometryRow row) => KindKey(row.Kind.Value["Geometry".Length..]);
    private static string KindKey(string name) => name switch
    {
        "Shape" => "Shape", "Merge" => "GeometryMerge", "CopyToPoints" => "CopyToPoints", "PointSet" => "GeometryPointSet", _ => "Modifier." + name
    };
    private static string DescriptionKey(string kindKey) => kindKey.Split('.') is [var domain, var name] ? $"{domain}Desc.{name}" : kindKey + "Desc";

    private string ShapeSummary(ProceduralRecipe shape)
    {
        var text = $"{T("Shape." + ProceduralResourceSchema.ShapeNames[shape.Shape])} · {shape.SegmentsU}×{shape.SegmentsV}";
        var description = StageDescription("ShapeDesc");
        return string.IsNullOrEmpty(description) ? text : $"{text}\n{description}";
    }

    // The steps that a card reads are named when it does not simply go on with the card above it.
    private string ModelSummary(int index)
    {
        var row = _rows[index];
        if (row.Shape is { } shape) return ShapeSummary(shape);
        if (row.Sweep is { } sweep) return SweepSummary(sweep);
        if (row.Mesh is { } mesh) return $"{PointSetName(mesh.PointSet)}\n{StageDescription(DescriptionKey(KindKey(row)))}";
        var description = StageDescription(DescriptionKey(KindKey(row)));
        var reads = row.Inputs.Select(StepName).ToList();
        if (row.Copies?.PointSet is { } set) reads.Add(PointSetName(set));
        return reads.Count == 1 && row.Inputs is [var input] && input == index - 1 ? description
            : $"{string.Format(T("Reads"), string.Join(", ", reads))} · {description}";
    }

    private string SweepSummary(GeometrySweep sweep) => sweep.Revolves
        ? $"{(sweep.Path == GeometrySweep.PointSetPath ? PointSetName(sweep.PointSet) : T(ProfileKey(Profile(sweep))))} · {sweep.Sides}×{sweep.Segments}\n{StageDescription("ModifierDesc.Revolve")}"
        : $"{(sweep.Path == GeometrySweep.PointSetPath ? PointSetName(sweep.PointSet) : T(PathKey(sweep.Path)))} · {T(SectionKey(sweep.Section))} · {sweep.Sides}×{sweep.Segments}\n{StageDescription("ModifierDesc.Sweep")}";

    private static string PathKey(int path) => "SweepPath." + Capital(GeometrySweep.Paths[path]);
    private static int Profile(GeometrySweep sweep) => Array.IndexOf(GeometrySweep.ProfilePaths, sweep.Path);
    private static string ProfileKey(int profile) => GeometrySweep.Profiles[profile] is ProceduralGeometryGraph.FromPointSet ? "SweepPath.PointSet" : "RevolveProfile." + Capital(GeometrySweep.Profiles[profile]);
    private static string SectionKey(int section) => "SweepSection." + Capital(GeometrySweep.Sections[section]);
    private static string Capital(string name) => char.ToUpperInvariant(name[0]) + name[1..];

    private string StepName(int row) => row == 0 ? T(KindKey(_rows[0])) : $"#{Number(row - 1)}";

    private static string PointSetName(string name) => name.Length > 0 ? "▲ " + name : LocalizationService.Shared.Get("PointSet.None");

    private void EditRow(int index, Func<GeometryRow, GeometryRow> edit) =>
        Save(GeometryGraphEdits.Set(_node.ChildGraph!, edit(_rows[index])));

    private void Modify(int index, Func<ProceduralModifier, ProceduralModifier> edit) =>
        EditRow(index + 1, row => row with { Modifier = edit(row.Modifier!) });

    private void AddRow(GraphNodeKind kind, int after)
    {
        var graph = GeometryGraphEdits.Insert(_node.ChildGraph!, _rows[after].Id, kind, out var id);
        _selected = after;
        _selectedStage = id;
        Save(graph);
    }

    private void MoveRow(int from, int to)
    {
        GraphSnapshot graph;
        try { graph = GeometryGraphEdits.Move(_node.ChildGraph!, _rows[from].Id, _rows[to].Id, before: to < from); }
        catch (InvalidDataException error) { _status.Text = error.Message; return; }
        _selectedStage = _rows[from].Id;
        Save(graph);
    }

    private void RemoveRow(int index)
    {
        GraphSnapshot graph;
        try { graph = GeometryGraphEdits.Remove(_node.ChildGraph!, _rows[index].Id); }
        catch (InvalidDataException error) { _status.Text = error.Message; return; }
        _selected = Math.Min(index - 1, ProceduralGeometryGraph.Read(graph).Count - 2);
        _selectedStage = null;
        Save(graph);
    }

    private void RowInspector(Panel parent, int index)
    {
        var current = _rows[index];
        if (current.Inputs.Count == 0)
        {
            string[] sources = [ProceduralGeometryGraph.ShapeKind, ProceduralGeometryGraph.SweepKind, ProceduralGeometryGraph.MeshKind, ProceduralGeometryGraph.RevolveKind, ProceduralGeometryGraph.FillKind];
            Choice(parent, "GeometrySource", [T("Shape"), T("Modifier.Sweep"), LocalizationService.Shared.Get("PointSet.PointSet"), T("Modifier.Revolve"), T("Modifier.Fill")], Array.IndexOf(sources, current.Kind.Value),
                kind => Save(GeometryGraphEdits.SetSource(_node.ChildGraph!, current.Id, new(sources[kind]))));
        }
        if (current.Mesh is { } mesh) PointSetChoice(parent, mesh.PointSet, set => EditRow(index, row => row with { Mesh = row.Mesh! with { PointSet = set } }), mesh.Fill is null ? null : T("FillLines"));
        if (current.Mesh?.Fill is { } fill) FillInspector(parent, index, fill);
        if (current.Shape is not null) ShapeInspector(index);
        if (current.Sweep is { } sweep) SweepInspector(parent, index, sweep);
        if (current.Modifier is { } modifier) ModifierInspector(parent, index - 1, modifier);
        if (current.Copies is { } copies) CopiesInspector(parent, index, copies);
        if (current.Part is { } part) PartInspector(parent, index, part);
        if (current.Keeps) Toggle(parent, "PartRest", current.Rest, b => EditRow(index, row => row with { Rest = b }));
    }

    private void PartInspector(Panel parent, int index, GeometryPart part)
    {
        void Edit(Func<GeometryPart, GeometryPart> edit) => EditRow(index, row => row with { Part = edit(row.Part!) });
        void Uv(string key, float[] value, Func<GeometryPart, float[], GeometryPart> set)
        {
            Number(parent, T(key) + " U", value[0], v => Edit(x => set(x, [v, value[1]])));
            Number(parent, T(key) + " V", value[1], v => Edit(x => set(x, [value[0], v])));
        }
        Choice(parent, "PartBy", [.. GeometryPart.Rules.Select(rule => T("PartBy." + Capital(rule)))], part.By, by => Edit(x => x with { By = by }));
        switch (part.By)
        {
            case GeometryPart.Box:
                Vector(parent, "PartCenter", part.Center, v => Edit(x => x with { Center = v }));
                Vector(parent, "PartSize", part.Size, v => Edit(x => x with { Size = v }));
                break;
            case GeometryPart.ByDirection:
                Vector(parent, "PartDirection", part.Direction, v => Edit(x => x with { Direction = v }));
                Number(parent, T("PartAngle"), part.Angle, v => Edit(x => x with { Angle = v }));
                break;
            case GeometryPart.Uv:
                Uv("PartUvFrom", part.UvFrom, (x, v) => x with { UvFrom = v });
                Uv("PartUvTo", part.UvTo, (x, v) => x with { UvTo = v });
                break;
            case GeometryPart.EveryFew:
                Number(parent, T("PartFirst"), part.First, v => Edit(x => x with { First = (int)v }), whole: (0, 1000000));
                Number(parent, T("PartRun"), part.Run, v => Edit(x => x with { Run = (int)v }), whole: (1, 1000000));
                Number(parent, T("PartEvery"), part.Every, v => Edit(x => x with { Every = (int)v }), whole: (1, 1000000));
                break;
        }
        if (part.By != GeometryPart.Everything) Toggle(parent, "PartRest", part.Rest, b => Edit(x => x with { Rest = b }));
    }

    private void FillInspector(Panel parent, int index, GeometryFill fill)
    {
        void Edit(Func<GeometryFill, GeometryFill> edit) => EditRow(index, row => row with { Mesh = row.Mesh! with { Fill = edit(row.Mesh!.Fill!) } });
        Choice(parent, "FillHoles", [.. GeometryFill.HoleRules.Select(rule => T("FillHoles." + Capital(rule)))], fill.EveryInnerLine ? 1 : 0, rule => Edit(x => x with { EveryInnerLine = rule == 1 }));
        Number(parent, T("FillPrecision"), fill.Precision, v => Edit(x => x with { Precision = v }));
        Toggle(parent, "FillInnerPoints", fill.InnerPoints, b => Edit(x => x with { InnerPoints = b }));
        if (fill.InnerPoints) Number(parent, T("FillDistance"), fill.Distance, v => Edit(x => x with { Distance = v }));
        Toggle(parent, "FillFlipped", fill.Flipped, b => Edit(x => x with { Flipped = b }));
        ShowFillNote(parent, new(_rows[index].Id, _rows[index].Name, _rows[index].Mesh!.PointSet, fill));
    }

    // The same quiet line as on the card. Core fills the lines for it, so it comes a moment later.
    private async void ShowFillNote(Panel parent, SurfaceFillNotes.Request request)
    {
        var line = new TextBlock { Name = "FillNote", TextWrapping = Avalonia.Media.TextWrapping.Wrap, IsVisible = false };
        parent.Children.Add(line);
        var document = _workspace.Document.CreateSnapshot();
        line.Text = await Task.Run(() => SurfaceFillNotes.Of(document, request));
        line.IsVisible = line.Text is { Length: > 0 };
    }

    private void CopiesInspector(Panel parent, int index, GeometryCopies copies)
    {
        void Edit(Func<GeometryCopies, GeometryCopies> edit) => EditRow(index, row => row with { Copies = edit(row.Copies!) });
        void Points(string? set) => Save(GeometryGraphEdits.SetPoints(_node.ChildGraph!, _rows[index].Id, set));
        Choice(parent, "PointsFrom", [T("Geometry"), LocalizationService.Shared.Get("PointSet.PointSet")], copies.PointSet is null ? 0 : 1,
            from => Points(from == 0 ? null : _workspace.Document.PointSetNames().FirstOrDefault() ?? ""));
        if (copies.PointSet is { } chosen) PointSetChoice(parent, chosen, Points);
        Toggle(parent, "CopyAlign", copies.Align, b => Edit(x => x with { Align = b }));
        Number(parent, T("CopyScaleFrom"), copies.ScaleFrom, v => Edit(x => x with { ScaleFrom = v }));
        Number(parent, T("CopyScaleTo"), copies.ScaleTo, v => Edit(x => x with { ScaleTo = v }));
        Vector(parent, "CopyRotationFrom", copies.RotationFrom, v => Edit(x => x with { RotationFrom = v }));
        Vector(parent, "CopyRotationTo", copies.RotationTo, v => Edit(x => x with { RotationTo = v }));
        Number(parent, T("Seed"), copies.Seed, v => Edit(x => x with { Seed = Whole(v, 1000000, true) }), whole: (0, 1000000));
    }

    private void PointSetChoice(Panel parent, string chosen, Action<string> choose, string? label = null)
    {
        string[] names = [.. _workspace.Document.PointSetNames().Append(chosen).Prepend("").Distinct(StringComparer.Ordinal)]; // one that is gone stays in sight
        ChoiceText(parent, label ?? LocalizationService.Shared.Get("PointSet.PointSet"), names.Select(PointSetName), Array.IndexOf(names, chosen), item => choose(names[item]));
    }

    private void SweepInspector(Panel parent, int index, GeometrySweep sweep)
    {
        void Edit(Func<GeometrySweep, GeometrySweep> edit) => EditRow(index, row => row with { Sweep = edit(row.Sweep!) });
        void Pin(int number, float value, Func<GeometrySweep, float, GeometrySweep> set)
        {
            var label = T("Parameter." + ProceduralResourceSchema.ModelParameterName(sweep.Pins(default, null).Kind, number));
            var bit = 1u << number;
            Number(parent, label, value, v => Edit(x => set(x, v)),
                ExposeButton(label, (sweep.Exposed & bit) != 0, exposed => Edit(x => x with { Exposed = exposed ? x.Exposed | bit : x.Exposed & ~bit })));
        }
        void Curve(string key, GpuCurveData curve, Func<GeometrySweep, GpuCurveData, GeometrySweep> set)
        {
            parent.Children.Add(new TextBlock { Text = T(key) });
            var editor = new CurveKeysEditor(curve);
            editor.Committed += edited => Edit(x => set(x, edited));
            parent.Children.Add(editor);
        }
        var profile = sweep.Revolves;
        if (profile) Outline();
        else Section();
        Pin(0, sweep.Radius, (x, v) => x with { Radius = v });
        Curve(profile ? "RevolveCurve." + Capital(GeometrySweep.Profiles[Profile(sweep)]) : "SweepRadiusCurve", sweep.RadiusCurve, (x, curve) => x with { RadiusCurve = curve });
        Pin(1, sweep.Twist, (x, v) => x with { Twist = v });
        Curve(profile ? "RevolveTwistCurve" : "SweepTwistCurve", sweep.TwistCurve, (x, curve) => x with { TwistCurve = curve });
        if (sweep.FittingTwists() is { } twists)
            parent.Children.Add(new TextBlock { Name = "SweepFittingTwists", Text = string.Format(CultureInfo.InvariantCulture, T("SweepFittingTwists"), twists.Below, twists.Above), TextWrapping = Avalonia.Media.TextWrapping.Wrap });
        Pin(2, sweep.Start, (x, v) => x with { Start = v });
        Pin(3, sweep.End, (x, v) => x with { End = v });
        Choice(parent, profile ? "RevolveTexture" : "SweepTexture", [T("SweepTexture.Stretch"), T("SweepTexture.Tile")], sweep.Tile ? 1 : 0, tile => Edit(x => x with { Tile = tile == 1 }));
        if (sweep.Tile) Number(parent, T("SweepTileLength"), sweep.TileLength, v => Edit(x => x with { TileLength = v }));

        void Outline()
        {
            var flat = sweep.Path == GeometrySweep.FlatPath;
            // The number below means something else for each profile, so it starts again with a value that fits.
            Choice(parent, "RevolveProfile", Enumerable.Range(0, GeometrySweep.Profiles.Length).Select(item => T(ProfileKey(item))), Profile(sweep),
                item => Edit(x => x with { Path = GeometrySweep.ProfilePaths[item], Radius = item switch { 0 => .5f, 1 => 0, _ => 1 } }));
            if (sweep.Path == GeometrySweep.PointSetPath) PointSetChoice(parent, sweep.PointSet, set => Edit(x => x with { PointSet = set }));
            else if (!flat) Number(parent, T("RevolveHeight"), sweep.Length, v => Edit(x => x with { Length = v }));
            if (flat) Number(parent, T("RevolveInnerRadius"), sweep.PathRadius, v => Edit(x => x with { PathRadius = v }));
            if (flat) Number(parent, T("RevolveOuterRadius"), sweep.PathRadiusTo, v => Edit(x => x with { PathRadiusTo = v }));
            Number(parent, T("RevolveSegments"), sweep.Segments, v => Edit(x => x with { Segments = Whole(v, 256) }), whole: (1, 256));
            Number(parent, T("RevolveSides"), sweep.Sides, v => Edit(x => x with { Sides = Whole(v, 128) }), whole: (3, 128));
            Number(parent, T("RevolveOpening"), sweep.SweepDegrees, v => Edit(x => x with { SweepDegrees = v }));
            if (!flat) Toggle(parent, "Capped", sweep.Capped, b => Edit(x => x with { Capped = b }));
            Toggle(parent, "RevolveFlipped", sweep.Flipped, b => Edit(x => x with { Flipped = b }));
        }

        void Section()
        {
            var (line, circle, helix) = (sweep.Path == 0, sweep.Path == 1, sweep.Path == 2);
            Choice(parent, "SweepPath", Enumerable.Range(0, GeometrySweep.Paths.Length).Select(path => T(PathKey(path))), sweep.Path, path => Edit(x => x with { Path = path }));
            if (sweep.Path == GeometrySweep.PointSetPath) PointSetChoice(parent, sweep.PointSet, set => Edit(x => x with { PointSet = set }));
            if (line || helix) Number(parent, T("SweepLength"), sweep.Length, v => Edit(x => x with { Length = v }));
            if (circle || helix) Number(parent, T("SweepPathRadius"), sweep.PathRadius, v => Edit(x => x with { PathRadius = v }));
            if (helix) Number(parent, T("SweepPathRadiusTo"), sweep.PathRadiusTo, v => Edit(x => x with { PathRadiusTo = v }));
            if (helix) Number(parent, T("Turns"), sweep.Turns, v => Edit(x => x with { Turns = v }));
            Number(parent, T("SweepSegments"), sweep.Segments, v => Edit(x => x with { Segments = Whole(v, 256) }), whole: (1, 256));
            Choice(parent, "SweepSection", Enumerable.Range(0, GeometrySweep.Sections.Length).Select(section => T(SectionKey(section))), sweep.Section,
                section => Edit(x => x with { Section = section, Sides = section == 0 ? Math.Max(x.Sides, 3) : x.Sides }));
            Number(parent, T("SweepSides"), sweep.Sides, v => Edit(x => x with { Sides = Whole(v, 128) }), whole: (1, 128));
            if (sweep.Section == 0)
            {
                Number(parent, T("SweepOpening"), sweep.SweepDegrees, v => Edit(x => x with { SweepDegrees = v }));
                Toggle(parent, "Capped", sweep.Capped, b => Edit(x => x with { Capped = b }));
            }
        }
    }

    private void ModifierInspector(Panel stage, int row, ProceduralModifier m)
    {
        Toggle(stage, "Enabled", (m.Flags & 1) != 0, b => Modify(row, x => x with { Flags = b ? x.Flags | 1u : x.Flags & ~1u }));
        Toggle(stage, "Animated", (m.Flags & 16) != 0, b => Modify(row, x => x with { Flags = b ? x.Flags | 16u : x.Flags & ~16u }));
        if (m.Kind is <= 5 or 9 or 10) Choice(stage, "Axis", new[] { "X", "Y", "Z" }, m.Axis, a => Modify(row, x => x with { Axis = a }));
        if (m.Kind is 10 or 11) Number(stage, T("Count"), m.Count, v => Modify(row, x => x with { Count = Whole(v, 64) }), whole: (1, 64));
        if (m.Kind == 5) Number(stage, T("Parameter.Octaves"), m.Count, v => Modify(row, x => x with { Count = Whole(v, 8) }), whole: (1, 8));
        if (m.Kind == 5) Number(stage, T("Seed"), m.Seed, v => Modify(row, x => x with { Seed = Whole(v, 1000000, true) }), whole: (0, 1000000));
        if (m.Kind == 12) Number(stage, T("SmoothBelow"), m.SmoothBelow, v => Modify(row, x => x with { SmoothBelow = Whole(v, 180, true) }), whole: (0, 180));
        Toggle(stage, "CustomPivot", (m.Flags & 2) != 0, b => Modify(row, x => x with { Flags = b ? x.Flags | 2u : x.Flags & ~2u }));
        if (m.Kind == 9) Toggle(stage, "KeepOriginal", (m.Flags & 8) != 0, b => Modify(row, x => x with { Flags = b ? x.Flags | 8u : x.Flags & ~8u }));
        if (m.Kind == 10) Toggle(stage, "RadialArray", (m.Flags & 4) != 0, b => Modify(row, x => x with { Flags = b ? x.Flags | 4u : x.Flags & ~4u }));
    }

    private void ShapeInspector(int index)
    {
        var parent = _inspector;
        var shape = _rows[index].Shape!;
        void Edit(Func<ProceduralRecipe, ProceduralRecipe> edit) => EditRow(index, row => row with { Shape = edit(row.Shape!) });
        var shapeIndices = Enumerable.Range(1, ProceduralResourceSchema.ShapeNames.Length - 1).ToArray();
        if (shape.Shape == 0) shapeIndices = [0, .. shapeIndices];
        Choice(parent, "Shape", shapeIndices.Select(idx => T("Shape." + ProceduralResourceSchema.ShapeNames[idx])),
            Math.Max(0, Array.IndexOf(shapeIndices, shape.Shape)), i => Edit(shape => ShapeCards.WithShape(shape, ProceduralResourceSchema.ShapeNames[shapeIndices[i]])));
        Number(parent, T("SegmentsU"), shape.SegmentsU, v => Edit(shape => shape with { SegmentsU = Whole(v, 256) }), whole: (1, 256));
        if (!ShapeCards.IsEven(ProceduralResourceSchema.ShapeNames[shape.Shape])) Number(parent, T("SegmentsV"), shape.SegmentsV, v => Edit(shape => shape with { SegmentsV = Whole(v, 128) }), whole: (1, 128));
        Vector(parent, "Size", shape.Size, v => Edit(shape => shape with { Size = v }));
        Number(parent, T("InnerRadius"), shape.InnerRadius, v => Edit(shape => shape with { InnerRadius = v }));
        Number(parent, T("Sweep"), shape.SweepDegrees, v => Edit(shape => shape with { SweepDegrees = v }));
        Number(parent, T("Turns"), shape.Turns, v => Edit(shape => shape with { Turns = v }));
        Number(parent, T(ProceduralResourceSchema.ShapeNames[shape.Shape] == "RoundedBox" ? "CornerRadius" : "TubeRadius"), shape.TubeRadius, v => Edit(shape => shape with { TubeRadius = v }));
        Toggle(parent, "Capped", shape.Capped, b => Edit(shape => shape with { Capped = b }));
        Choice(parent, "Pivot", new[] { "Center", "Base", "Tip", "Origin", "Custom", "Start", "End", "Vertex" }.Select(n => T("Pivot." + n)),
            (int)shape.PivotMode, i => Edit(shape => shape with { PivotMode = (uint)i }));
        Vector(parent, "Pivot", shape.Pivot, v => Edit(shape => shape with { Pivot = v }));
        if (shape.PivotMode == 7) Number(parent, T("PivotVertex"), shape.PivotVertex, v => Edit(shape => shape with { PivotVertex = Whole(v, 65535, true) }), whole: (0, 65535));
    }
}
