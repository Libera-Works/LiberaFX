using System.Text.Json;
using LiberaFx.Models.Graph;

namespace LiberaFx.Converter.Cpu;

/// <summary>Where on a shape an emitter puts its particles.</summary>
public enum EmitPick { Points, Surface, Edge, Inside }

/// <summary>A sphere, box or circle that a formula can stand for: no modifiers, no moving values, its middle at its pivot.</summary>
/// <param name="Shape">"Sphere", "Box" or "Disk".</param>
/// <param name="Standing">A circle that stands in the XY plane instead of lying on the ground (<see cref="EmitShapes.FacingModifier"/>).</param>
public sealed record BareShape(string Shape, float[] Size, bool Standing);

/// <summary>What an emitter has to know of a Point Set. <see cref="Ability"/> is null while it is not known.</summary>
/// <param name="Unfilled">Why a solid cannot be filled all the same: a key of <see cref="EmitShapes.Reasons"/>.</param>
/// <param name="Middle">The middle of a solid's volume, when the host measured it.</param>
public sealed record EmitSource(string Name, GraphNodeSnapshot? Source, ShapeAbility? Ability, bool Imported, BareShape? Bare, bool Modified,
    string? Unfilled = null, float[]? Middle = null)
{
    /// <summary>Whether the formula answers this pick, so that nobody needs the points of the set for it.</summary>
    public bool Formula(EmitPick pick) => Bare is { } bare && pick == (bare.Shape == "Disk" ? EmitPick.Edge : EmitPick.Inside);
}

/// <summary>
/// What a shape of the Attribute Graph gives an emitter (#192, docs/design/shape-attribute.md §2): which picks fit, and
/// the sentence for one that does not. The editor shows it at the grey choice, the export stops with it.
/// </summary>
public static class EmitShapes
{
    public const string NodeKind = "EmitFromShape";
    public static readonly string[] Picks = ["points", "surface", "edge", "inside"];

    /// <summary>
    /// Works out the ability and the middle of a Procedural Model from its faces; set by the host that can run Core. Without it, or when it
    /// gives null, only what the graph says is known.
    /// </summary>
    public static Func<GraphNodeSnapshot, ShapeFaces?>? Measure { get; set; }

    public static EmitPick Pick(string value) => Array.IndexOf(Picks, value) is var index and >= 0
        ? (EmitPick)index : throw new InvalidDataException($"Unknown pick '{value}'. Use points, surface, edge or inside.");

    /// <summary>The English sentences; the translations "PointSet.PickNo.*" say the same.</summary>
    public static readonly IReadOnlyDictionary<string, string> Reasons = new Dictionary<string, string>(StringComparer.Ordinal)
    {
        ["Open"] = "'{0}' is open, so it has no inside. Use Surface.",
        ["Imported"] = "The inside of an imported model is not known yet. Use Surface, or a Sphere or Box of about its size.",
        ["Bent"] = "'{0}' is bent too far to fill it. Use Surface.",
        ["Folded"] = "The middle of '{0}' does not see all of its faces, so it cannot be filled. Use Surface.",
        ["NotReady"] = "The inside of '{0}' is not known yet. Use Surface.",
        ["Moves"] = "'{0}' changes its form while it plays, so it cannot be filled. Use Surface.",
        ["Weighted"] = "The weights of '{0}' belong to its surface, so it cannot be filled. Use Surface, or take the Point Set Weight away.",
        ["LinesInside"] = "'{0}' is a line, so it has no inside. Use Edge.",
        ["LinesSurface"] = "'{0}' is a line, so it has no surface. Use Edge.",
        ["Points"] = "'{0}' has points without faces. Use Points.",
        ["ClosedEdge"] = "'{0}' is closed, so it has no edge. Use Surface.",
        ["Edge"] = "The edge of '{0}' is not known yet. Use Surface.",
        ["Unknown"] = "What '{0}' can do is not known here, because its faces could not be made. Use Surface, or put the native library of LIBERA FX beside the converter.",
        ["Location"] = "A place inside '{0}', or on the edge of a circle, has no Location. Use Position, or pick Surface."
    };

    /// <summary>
    /// Why <paramref name="pick"/> does not fit, as a key of <see cref="Reasons"/>; null when it fits, or when it is not known yet.
    /// An editor shows the latter as free until the faces are there; an export takes <see cref="ExportRefusal"/>.
    /// </summary>
    public static string? Refusal(EmitSource source, EmitPick pick)
    {
        if (pick == EmitPick.Points || source.Formula(pick) || source.Ability is not { } ability) return null;
        if (ability == ShapeAbility.Points) return "Points";
        if (ability == ShapeAbility.Lines) return pick switch { EmitPick.Edge => null, EmitPick.Inside => "LinesInside", _ => "LinesSurface" };
        return pick switch
        {
            EmitPick.Surface => null,
            EmitPick.Edge => ability == ShapeAbility.Open || source.Imported ? "Edge" : "ClosedEdge",
            _ when source.Imported => "Imported",
            _ => ability switch
            {
                ShapeAbility.Open => "Open",
                ShapeAbility.Folded => source.Modified ? "Bent" : "Folded",
                _ => source.Unfilled
            }
        };
    }

    /// <summary>The same for an export, which has nothing to wait for: a pick that needs the faces stops when they are not known.</summary>
    public static string? ExportRefusal(EmitSource source, EmitPick pick) =>
        source.Ability is null && pick is (EmitPick.Edge or EmitPick.Inside) && !source.Formula(pick) ? "Unknown" : Refusal(source, pick);

    public static string Text(string reason, string name) => string.Format(Reasons[reason], name);

    /// <summary>The Point Set <paramref name="name"/> of a document, or null when it has none of that name.</summary>
    public static EmitSource? Find(GraphSnapshot root, string name, Func<GraphNodeSnapshot, ShapeFaces?>? measure = null)
    {
        if (GraphLayers.Find(root, GraphLayer.Attribute)?.ChildGraph is not { } graph) return null;
        graph = ShapeCards.Expand(graph);
        var output = graph.Nodes.FirstOrDefault(node => node.Kind.Value == PointSetTable.OutputKind && PointSetTable.OutputName(node) == name);
        if (output is null) // the second and later splines of an Engine Spline
            return PointSetTable.Names(root).Contains(name, StringComparer.Ordinal) ? new(name, null, ShapeAbility.Lines, false, null, false) : null;
        GraphNodeSnapshot? source;
        try { source = PointSetTable.Source(graph, output.Id)?.Source; }
        catch (InvalidDataException) { source = null; } // an unfinished chain; the export says what is missing
        if (source is null) return new(name, null, null, false, null, false);
        if (!ShapeCards.IsModel(source)) return new(name, source, AbilityOf(source, null),
            PointSetTable.IsEngineMeshKind(source.Kind.Value) || BakedPointSources.Find(source.Kind.Value) is not null, null, false);
        // A model made from another Point Set takes its faces from an engine's mesh: only the effect has them.
        if (GeometryPointSetBinding.ReadsPointSets(source)) return new(name, source, ShapeAbility.Surface, true, null, false);
        // Cards between the shape and its name (weights, colours, a constraint) belong to the points.
        var direct = graph.Connections.Any(edge => edge.SourceNodeId == source.Id && edge.TargetNodeId == output.Id) &&
            graph.Connections.All(edge => edge.TargetNodeId != source.Id) && !Frozen(output);
        ProceduralRecipe recipe;
        try { recipe = ProceduralResourceSchema.ReadEffective(source); }
        catch (InvalidDataException) { return new(name, source, null, false, null, false); }
        var bare = direct ? Bare(recipe) : null;
        var faces = bare is not null ? new ShapeFaces(bare.Shape == "Disk" ? ShapeAbility.Open : ShapeAbility.Solid) : (measure ?? Measure)?.Invoke(source);
        return new(name, source, faces?.Ability, false, bare, recipe.GeometryRows is not null || recipe.Modifiers.Any(On), Unfilled(graph, output, source, recipe), faces?.Middle);
    }

    // The pyramids of a solid are weighed once, from its form at the start, and stand in the place of any other weights; the
    // middle is a number of the program. So a wire into the shape counts as moving, whatever feeds it.
    private static string? Unfilled(GraphSnapshot graph, GraphNodeSnapshot output, GraphNodeSnapshot source, ProceduralRecipe recipe)
    {
        if (Frozen(output) || Services.PointSets.PointSetLibrary.Use(source) is not null) return "NotReady";
        if (recipe.AnimatedBase || graph.Connections.Any(edge => edge.TargetNodeId == source.Id) || GeometryBudget.Changing(ProceduralGeometryGraph.Rows(recipe), _ => 0)[^1] ||
            PointSetTable.Constrain(graph, output.Id) is not null || PointSetTable.ConstraintShapeCards(graph, output.Id).Count != 0) return "Moves";
        return PointSetTable.Source(graph, output.Id)?.Weighting is not null ? "Weighted" : null;
    }

    /// <summary>The mark of a source node of the Attribute Graph; <paramref name="measure"/> says it of a Procedural Model.</summary>
    public static ShapeAbility? AbilityOf(GraphNodeSnapshot source, Func<GraphNodeSnapshot, ShapeAbility?>? measure) => ShapeCards.IsModel(source)
        ? GeometryPointSetBinding.ReadsPointSets(source) ? ShapeAbility.Surface : measure?.Invoke(source)
        : PointSetTable.IsEngineMeshKind(source.Kind.Value) ? ShapeAbility.Surface
        : BakedPointSources.Find(source.Kind.Value) is { } baked ? baked.Ability(source)
        : source.Kind.Value is PointSetTable.ProceduralSplineKind or PointSetTable.EngineSplineKind or PointSetTable.TopologyKind ? ShapeAbility.Lines : ShapeAbility.Points;

    private static bool Frozen(GraphNodeSnapshot output) => PointSetTable.EffectiveValue(output, "useFrozen").ValueKind == JsonValueKind.True;
    private static bool On(ProceduralModifier modifier) => (modifier.Flags & 1) != 0;

    public static BareShape? Bare(ProceduralRecipe recipe)
    {
        if (recipe.GeometryRows is not null || recipe.AnimatedBase || recipe.PivotMode != 0) return null;
        var shape = ProceduralResourceSchema.ShapeNames[recipe.Shape];
        var modifiers = recipe.Modifiers.Where(On).ToArray();
        var standing = shape == "Disk" && modifiers.Length == 1 && IsFacing(modifiers[0]);
        return shape is "Sphere" or "Box" or "Disk" && (standing || modifiers.Length == 0) ? new(shape, recipe.Size, standing) : null;
    }

    private const int TransformKind = 8, RotateX = 3, ScaleX = 6;

    /// <summary>The Transform that stands a circle up, so that it faces along Z as the circle of an emitter always did.</summary>
    public static ProceduralModifier FacingModifier()
    {
        var modifier = ProceduralGeometryGraph.CreateModifier(TransformKind);
        var values = new float[modifier.Values.Length];
        values[RotateX] = 90;
        values[ScaleX] = values[ScaleX + 1] = values[ScaleX + 2] = 1;
        return modifier with { Name = "Facing", Values = values };
    }

    public static bool IsFacing(ProceduralModifier modifier) => modifier.Kind == TransformKind && modifier.Flags == 1 && modifier.Exposed == 0 &&
        modifier.Values.Select((value, index) => value == (index == RotateX ? 90 : index is >= ScaleX and < ScaleX + 3 ? 1 : 0)).All(same => same);
}
