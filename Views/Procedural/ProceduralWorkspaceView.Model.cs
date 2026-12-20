using Avalonia.Controls;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Views.Procedural;

// #192: the stack of a Procedural Model. Its cards are the rows of the geometry graph, and every edit is one of the graph
// (GeometryGraphEdits): branches and the nodes that the stack does not show stay as they are.
public sealed partial class ProceduralWorkspaceView
{
    private static readonly string[] GeometryChoices = [.. ProceduralResourceSchema.ModifierNames, "Merge", "CopyToPoints"];

    private int StageCount(ProceduralRecipe r) => Model ? _rows.Count - 1 : r.Operations.Length;
    private Guid StageId(ProceduralRecipe r, int index) => Model ? _rows[index + 1].Id : r.Operations[index].Id;

    private static string KindKey(GeometryRow row) => KindKey(row.Kind.Value["Geometry".Length..]);
    private static string KindKey(string name) => name switch
    {
        "Shape" => "Shape", "Merge" => "GeometryMerge", "CopyToPoints" => "CopyToPoints", _ => "Modifier." + name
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
        var description = StageDescription(DescriptionKey(KindKey(row)));
        var reads = row.Inputs.Select(StepName).ToList();
        if (row.Copies?.PointSet is { } set) reads.Add(PointSetName(set));
        return reads.Count == 1 && row.Inputs is [var input] && input == index - 1 ? description
            : $"{string.Format(T("Reads"), string.Join(", ", reads))} · {description}";
    }

    private string StepName(int row) => row == 0 ? T("Shape") : $"#{Number(row - 1)}";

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
        if (current.Shape is not null) ShapeInspector(index);
        if (current.Modifier is { } modifier) ModifierInspector(parent, index - 1, modifier);
        if (current.Copies is { } copies) CopiesInspector(parent, index, copies);
    }

    private void CopiesInspector(Panel parent, int index, GeometryCopies copies)
    {
        void Edit(Func<GeometryCopies, GeometryCopies> edit) => EditRow(index, row => row with { Copies = edit(row.Copies!) });
        void Points(string? set) => Save(GeometryGraphEdits.SetPoints(_node.ChildGraph!, _rows[index].Id, set));
        var names = _workspace.Document.PointSetNames().ToList();
        Choice(parent, "PointsFrom", [T("Geometry"), LocalizationService.Shared.Get("PointSet.PointSet")], copies.PointSet is null ? 0 : 1,
            from => Points(from == 0 ? null : names.FirstOrDefault() ?? ""));
        if (copies.PointSet is { } chosen)
        {
            names = [.. names.Append(chosen).Prepend("").Distinct(StringComparer.Ordinal)]; // one that is gone stays in sight
            ChoiceText(parent, LocalizationService.Shared.Get("PointSet.PointSet"), names.Select(PointSetName), names.IndexOf(chosen), item => Points(names[item]));
        }
        Toggle(parent, "CopyAlign", copies.Align, b => Edit(x => x with { Align = b }));
        Number(parent, T("CopyScaleFrom"), copies.ScaleFrom, v => Edit(x => x with { ScaleFrom = v }));
        Number(parent, T("CopyScaleTo"), copies.ScaleTo, v => Edit(x => x with { ScaleTo = v }));
        Vector(parent, "CopyRotationFrom", copies.RotationFrom, v => Edit(x => x with { RotationFrom = v }));
        Vector(parent, "CopyRotationTo", copies.RotationTo, v => Edit(x => x with { RotationTo = v }));
        Number(parent, T("Seed"), copies.Seed, v => Edit(x => x with { Seed = Whole(v, 1000000, true) }));
    }

    private void ModifierInspector(Panel stage, int row, ProceduralModifier m)
    {
        Toggle(stage, "Enabled", (m.Flags & 1) != 0, b => Modify(row, x => x with { Flags = b ? x.Flags | 1u : x.Flags & ~1u }));
        Toggle(stage, "Animated", (m.Flags & 16) != 0, b => Modify(row, x => x with { Flags = b ? x.Flags | 16u : x.Flags & ~16u }));
        if (m.Kind is <= 5 or 9 or 10) Choice(stage, "Axis", new[] { "X", "Y", "Z" }, m.Axis, a => Modify(row, x => x with { Axis = a }));
        if (m.Kind is 10 or 11) Number(stage, T("Count"), m.Count, v => Modify(row, x => x with { Count = Whole(v, 64) }));
        if (m.Kind == 5) Number(stage, T("Parameter.Octaves"), m.Count, v => Modify(row, x => x with { Count = Whole(v, 8) }));
        if (m.Kind == 5) Number(stage, T("Seed"), m.Seed, v => Modify(row, x => x with { Seed = Whole(v, 1000000, true) }));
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
            Math.Max(0, Array.IndexOf(shapeIndices, shape.Shape)), i => Edit(shape => shape with { Shape = shapeIndices[i] }));
        Number(parent, T("SegmentsU"), shape.SegmentsU, v => Edit(shape => shape with { SegmentsU = Whole(v, 256) }));
        Number(parent, T("SegmentsV"), shape.SegmentsV, v => Edit(shape => shape with { SegmentsV = Whole(v, 128) }));
        Vector(parent, "Size", shape.Size, v => Edit(shape => shape with { Size = v }));
        Number(parent, T("InnerRadius"), shape.InnerRadius, v => Edit(shape => shape with { InnerRadius = v }));
        Number(parent, T("Sweep"), shape.SweepDegrees, v => Edit(shape => shape with { SweepDegrees = v }));
        Number(parent, T("Turns"), shape.Turns, v => Edit(shape => shape with { Turns = v }));
        Number(parent, T("TubeRadius"), shape.TubeRadius, v => Edit(shape => shape with { TubeRadius = v }));
        Toggle(parent, "Capped", shape.Capped, b => Edit(shape => shape with { Capped = b }));
        Choice(parent, "Pivot", new[] { "Center", "Base", "Tip", "Origin", "Custom", "Start", "End", "Vertex" }.Select(n => T("Pivot." + n)),
            (int)shape.PivotMode, i => Edit(shape => shape with { PivotMode = (uint)i }));
        Vector(parent, "Pivot", shape.Pivot, v => Edit(shape => shape with { Pivot = v }));
        if (shape.PivotMode == 7) Number(parent, T("PivotVertex"), shape.PivotVertex, v => Edit(shape => shape with { PivotVertex = Whole(v, 65535, true) }));
    }
}
