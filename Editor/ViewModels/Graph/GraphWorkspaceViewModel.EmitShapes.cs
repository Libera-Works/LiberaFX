using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Settings;

namespace LiberaFx.ViewModels.Graph;

// Emit from Shape (#192): what a Spawn shows of a shape of the Attribute Graph, and the edits of that shape from there.
public sealed partial class GraphWorkspaceViewModel
{
    /// <summary>A Point Set as an emitter sees it. The ability of a model is null until its faces are made (<see cref="PointSetCardStats.Changed"/>).</summary>
    public EmitSource? EmitSourceOf(string name) => name.Trim() is { Length: > 0 } trimmed
        ? EmitShapes.Find(_document.CreateSnapshot(), trimmed, model => PointSetCardStats.Get(model)?.Ability is { } ability ? new(ability) : null) : null;

    /// <summary>The shape card of that name with its recipe, when the card shows it as one shape with modifiers.</summary>
    public (GraphNodeSnapshot Card, ProceduralRecipe Recipe)? ShapeCardOf(string name)
    {
        if (name.Trim() is not { Length: > 0 } trimmed ||
            GraphLayers.Find(_document.CreateSnapshot(), GraphLayer.Attribute)?.ChildGraph?.Nodes.FirstOrDefault(node => ShapeCards.Name(node) == trimmed) is not { } card) return null;
        try { return ProceduralResourceSchema.ReadEffective(card) is { GeometryRows: null } recipe ? (card, recipe) : null; }
        catch (InvalidDataException) { return null; } // an unfinished graph is edited where it is seen whole
    }

    /// <summary>How many nodes and GPU particles of the document name the Point Set.</summary>
    public int PointSetUses(string name)
    {
        name = name.Trim();
        int Count(GraphSnapshot graph) => graph.Nodes.Sum(node =>
            (node.Parameters?.Any(value => value.Id is "pointSet" or "fitTo" && value.Value.ValueKind == System.Text.Json.JsonValueKind.String &&
                value.Value.GetString()?.Trim() == name) == true ||
             node.KindDomain == "GpuParticle" && GpuPointSets.Used(GpuParticleEditorService.ReadState(node).Program).Contains(name, StringComparer.Ordinal) ? 1 : 0) +
            (node.ChildGraph is { } child && !EffectNodeSchema.IsEffect(node) ? Count(child) : 0)); // a placed effect has names of its own
        return name.Length == 0 ? 0 : Count(_document.CreateSnapshot());
    }

    /// <summary>A document for a place that has the Point Sets <paramref name="taken"/>: its shape cards get free names, and its nodes and
    /// GPU particles that read them follow.</summary>
    private static GraphSnapshot WithFreeShapes(GraphSnapshot document, IEnumerable<string> taken)
    {
        if (GraphLayers.Find(document, GraphLayer.Attribute) is not { ChildGraph: { } shapes } layer) return document;
        var cards = shapes.Nodes.Select(ShapeCards.Name).ToHashSet(StringComparer.Ordinal);
        var free = ShapeCards.WithFreeNames(shapes, [.. taken, .. PointSetTable.Names(document).Where(name => !cards.Contains(name))]);
        var names = shapes.Nodes.Zip(free.Nodes, (before, after) => (Before: ShapeCards.Name(before), After: ShapeCards.Name(after)))
            .Where(pair => pair.Before != pair.After).ToDictionary(pair => pair.Before, pair => pair.After, StringComparer.Ordinal);
        if (names.Count == 0) return document;
        string? New(string? name) => name is not null && names.TryGetValue(name.Trim(), out var renamed) ? renamed : null;
        GraphNodeSnapshot Read(GraphNodeSnapshot node)
        {
            node = node with
            {
                ChildGraph = node.ChildGraph is { } child && !EffectNodeSchema.IsEffect(node) ? Follow(child) : node.ChildGraph,
                Parameters = node.Parameters?.Select(value => value.Id is "pointSet" or "fitTo" && value.Value.ValueKind == System.Text.Json.JsonValueKind.String &&
                    New(value.Value.GetString()) is { } name ? value with { Value = System.Text.Json.JsonSerializer.SerializeToElement(name) } : value).ToArray()
            };
            if (node.KindDomain != "GpuParticle") return node;
            var state = GpuParticleEditorService.ReadState(node);
            return !GpuPointSets.Used(state.Program).Any(names.ContainsKey) ? node : GpuParticleEditorService.WithState(node, state with
            {
                Program = state.Program with
                {
                    Flow = [.. state.Program.Flow.Select(step => New(step.SpawnShape?.PointSet) is { } name ? step with { SpawnShape = step.SpawnShape! with { PointSet = name } } : step)],
                    Kernels = [.. state.Program.Kernels.Select(kernel => kernel with { Nodes = [.. kernel.Nodes.Select(item =>
                        item.Op is GpuOp.PointSetSample or GpuOp.PointSetCount && New(item.Resource) is { } name ? item with { Resource = name } : item)] })]
                }
            });
        }
        GraphSnapshot Follow(GraphSnapshot graph) => graph with { Nodes = [.. graph.Nodes.Select(Read)] };
        document = document with { Nodes = [.. document.Nodes.Select(node => node.Id == layer.Id ? node with { ChildGraph = free } : node)] };
        return Follow(document);
    }

    /// <summary>The content of a placed effect for a Spawnable Group of <paramref name="document"/>, which can have no Attribute Graph of
    /// its own: its shape cards go to the document's, under free names. Null when the effect has more than shapes in its graphs.</summary>
    private static GraphSnapshot? WithShapesOf(GraphSnapshot document, GraphSnapshot copy, out GraphSnapshot content)
    {
        content = copy;
        var layers = copy.Nodes.Where(node => GraphLayers.IsLayer(node.Kind)).ToArray();
        if (layers.Length == 0) return document;
        if (layers is not [{ ChildGraph: { Connections.Count: 0 } shapes } layer] || layer.Kind != GraphLayers.AttributeKind ||
            !shapes.Nodes.All(node => ShapeCards.Name(node).Length > 0)) return null;
        content = WithFreeShapes(copy, PointSetTable.Names(document));
        var cards = content.Nodes.Single(node => node.Id == layer.Id).ChildGraph!.Nodes;
        content = content with { Nodes = [.. content.Nodes.Where(node => node.Id != layer.Id)] };
        var root = GraphLayers.Ensure(document, GraphLayer.Attribute, out var target);
        var graph = target.ChildGraph ?? new([], []);
        var below = graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.Y) + 480 - cards.Min(node => node.Y);
        return MapNode(root, target.Id, node => node with { ChildGraph = graph with { Nodes = [.. graph.Nodes, .. cards.Select(card => card with { Y = card.Y + below })] } });
    }

    /// <summary>A new shape card, which <paramref name="use"/> gives to its reader. One undo step.</summary>
    public string AddShapeFor(string shape, Func<GraphSnapshot, string, GraphSnapshot> use) =>
        AddCardFor((name, x) => ShapeCards.Create(shape, name, x, 0), shape == "Disk" ? "Circle" : shape, use);

    /// <summary>A copy of a shape card for one reader, so that its size no longer changes the others.</summary>
    public string CopyShapeFor(string name, Func<GraphSnapshot, string, GraphSnapshot> use)
    {
        if (ShapeCardOf(name) is not { } source) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.EmitNoCard", name));
        return AddCardFor((free, x) =>
        {
            var card = ShapeCards.Create("Sphere", free, x, source.Card.Y);
            var recipe = source.Recipe with { Modifiers = [.. source.Recipe.Modifiers.Select(modifier => modifier with { Id = Guid.NewGuid() })] };
            return card with
            {
                ChildGraph = ProceduralGeometryGraph.FromRecipe(recipe, card.Id),
                Parameters = [.. (source.Card.Parameters ?? []).Where(value => value.Id != ShapeCards.NameParameter), ShapeCards.NameValue(free)]
            };
        }, name.Trim(), use);
    }

    private string AddCardFor(Func<string, double, GraphNodeSnapshot> create, string wanted, Func<GraphSnapshot, string, GraphSnapshot> use)
    {
        var name = ShapeCards.FreeName(wanted, PointSetNames());
        EditDocument(HostTexts.Get("History.AddShape", "Add shape {0}", name), before =>
        {
            var root = GraphLayers.Ensure(before, GraphLayer.Attribute, out var layer);
            var graph = layer.ChildGraph ?? new([], []);
            var card = create(name, graph.Nodes.Count == 0 ? 0 : graph.Nodes.Max(node => node.X) + 240);
            return use(MapNode(root, layer.Id, node => node with { ChildGraph = graph with { Nodes = [.. graph.Nodes, card] } }), name);
        });
        return name;
    }

    /// <summary>Changes the recipe of a shape card from any graph of the document.</summary>
    public void EditShapeCard(string name, Func<ProceduralRecipe, ProceduralRecipe> edit)
    {
        if (ShapeCardOf(name) is not { } source) throw new InvalidOperationException(LocalizationService.Shared.Get("PointSet.EmitNoCard", name));
        var recipe = edit(source.Recipe);
        try { ProceduralResourceSchema.Validate(recipe, "ProceduralModel"); }
        catch (InvalidDataException error) { throw new InvalidOperationException(error.Message, error); }
        EditDocument(HostTexts.Get("History.EditShape", "Edit shape {0}", name), before => MapNode(before, source.Card.Id, card => ProceduralGraph.WithRecipe(card, recipe)));
    }

    /// <summary>The document with parameters of one node set, for the edits above.</summary>
    internal static GraphSnapshot WithParameters(GraphSnapshot root, Guid node, params NodeParameterSnapshot[] values) => MapNode(root, node, item => item with
    {
        Parameters = [.. (item.Parameters ?? []).Where(old => values.All(value => value.Id != old.Id)), .. values]
    });

    private void EditDocument(string description, Func<GraphSnapshot, GraphSnapshot> edit)
    {
        if (IsReadOnly) throw new InvalidOperationException("The graph is read-only.");
        var before = _document.CreateSnapshot();
        var after = edit(before);
        if (!GraphSnapshot.ContentEquals(before, after)) ExecuteEdit(new ReplaceGraphSnapshotCommand(_document, before, after, description));
    }
}
