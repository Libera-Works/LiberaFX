using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

/// <summary>
/// #114: a Procedural Texture's and Material's stages as a graph of image nodes: the nodes' definitions, the recipe the
/// compiler reads from the graph, the order of its rows, files saved without a graph, undo, copies and missing nodes.
/// </summary>
internal static class ProceduralGraphTests
{
    public static void Run()
    {
        Definitions();
        RoundTrip();
        OrderComesFromWires();
        BadGraphs();
        SavedWithoutGraph();
        Editing();
        Copies();
        MissingNode();
        DamagedGraphs();
        Console.WriteLine("Procedural graphs passed: image nodes, recipe round trip, row order, defaults on load, undo, copies, missing nodes, damaged graphs.");
    }

    // A file can hold anything: far too many nodes in one chain, a circle of them, one id twice. Opening the document and
    // reading its pins must work, and the compiler must say what is wrong; neither may run out of stack.
    private static void DamagedGraphs()
    {
        const int count = 20000;
        var owner = Node("ProceduralMaterial");
        var result = owner.ChildGraph!.Nodes.First(node => ProceduralPixelGraph.IsResult(node.Kind));
        var template = Node("ImageTransformUV");
        var input = GraphNodeDefinition.Find(template.Kind)!.InputPorts![0].Id;
        var chain = Enumerable.Range(0, count).Select(i => template with { Id = Guid.NewGuid(), Name = "Stage " + i }).ToArray();
        chain[0] = chain[0] with { Parameters = [.. (chain[0].Parameters ?? []).Where(item => item.Id != ProceduralGraph.ExposedParameter),
            new(ProceduralGraph.ExposedParameter, "string", ProceduralGraph.WithExposed(template.Kind, null,
                GraphNodeDefinition.Find(template.Kind)!.Parameters.First(item => ProceduralGraph.CanExpose(template.Kind, item.Id)).Id, true))] };
        var wires = Enumerable.Range(1, count - 1).Select(i => new GraphConnectionSnapshot(chain[i - 1].Id, chain[i].Id, input, "value")).ToArray();
        GraphNodeSnapshot With(IEnumerable<GraphNodeSnapshot> nodes, IEnumerable<GraphConnectionSnapshot> edges) => owner with
        {
            ChildGraph = owner.ChildGraph! with { Nodes = [.. nodes, result], Connections = [.. edges, new(chain[^1].Id, result.Id, "color", "value")] }
        };
        int Pins(GraphNodeSnapshot node) => ProceduralResourceSchema.Effective(GraphNodeDefinition.Find(node.Kind)!, node.Parameters, node.ChildGraph)
            .InputPorts!.Count;
        // The last node first, so that its whole chain is open at once.
        var deep = With(chain.Reverse(), wires);
        Require(ProceduralPixelGraph.PinOperations(deep.ChildGraph!).Select(op => op.Id).SequenceEqual(chain.Select(node => node.Id)),
            "Every node of a long chain comes after the one it reads.");
        Require(Pins(deep) == Pins(With([chain[0]], [])), "The pin of the first node of a long chain is still there.");
        var read = ProceduralResourceSchema.ReadEffective(deep);
        Require(read.Operations.Length == count && ProceduralPixelCompilation.Compile(read).Operations.Length == count, "A chain of thousands is read whole.");
        var circle = With(chain.Reverse(), [.. wires, new(chain[^1].Id, chain[0].Id, input, "value")]);
        Require(ProceduralPixelGraph.PinOperations(circle.ChildGraph!).Count == count, "A long circle still has its pins.");
        Rejected(() => ProceduralResourceSchema.ReadEffective(circle), "wired in a circle", "A long circle");
        foreach (var damaged in new[] { deep, circle })
        {
            using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(new([damaged], []));
            using var stream = new MemoryStream();
            new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
            stream.Position = 0;
            var loaded = ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
            if (damaged == deep) SpawnableGroupPackage.Compile(loaded);
            else Rejected(() => SpawnableGroupPackage.Compile(loaded), "wired in a circle", "Compiling a damaged graph");
            using var reopened = new GraphWorkspaceViewModel(new UndoRedoManager());
            reopened.InitializeFromSnapshot(loaded);
            Require(reopened.Nodes.Single().Id == damaged.Id, "A document with a damaged graph opens.");
        }
        var last = chain[^1];
        var twice = With([last, last with { Name = "Copy" }], []);
        Require(ProceduralPixelGraph.PinOperations(twice.ChildGraph!).Count == 1, "One id twice counts once.");
        Rejected(() => ProceduralResourceSchema.ReadEffective(twice), "same id as", "One id twice");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static void Rejected(Action action, string part, string what)
    {
        try { action(); }
        catch (InvalidDataException problem) when (problem.Message.Contains(part, StringComparison.Ordinal)) { return; }
        throw new InvalidOperationException($"{what} must be refused with '{part}'.");
    }

    private static GraphNodeSnapshot Node(string kind)
    {
        var definition = GraphNodeDefinition.Find(new GraphNodeKind(kind))!;
        return RenderGraphSchema.WithDefault(new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory));
    }

    private static string Program(GraphNodeSnapshot node) => ProceduralDefinitionWriter.Encode(ProceduralResourceSchema.Name(node.Kind)!,
        ProceduralPixelCompilation.Compile(ProceduralResourceSchema.ReadEffective(node)), node,
        Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId));

    // One image node per operator, with its inputs, values and defaults; material-only ones only in a material.
    private static void Definitions()
    {
        for (var kind = 0u; kind < ProceduralResourceSchema.PixelNames.Length; kind++)
        {
            var name = ProceduralResourceSchema.PixelNames[kind];
            var definition = GraphNodeDefinition.Find(new GraphNodeKind("Image" + name));
            if (ProceduralResourceSchema.IsRetired(kind)) continue;
            if (!ProceduralResourceSchema.IsAuthorable(kind)) { Require(definition is null, $"{name} is the compiler's own."); continue; }
            Require(definition is not null && ProceduralPixelGraph.Operator(definition.Kind) == kind, $"The image node '{name}' is missing.");
            Require(definition!.InputPorts!.Count == ProceduralResourceSchema.PixelInputCount(kind), $"{name} has the wrong inputs.");
            var named = Enumerable.Range(0, 12).Select(index => ProceduralResourceSchema.PixelParameterName((int)kind, index)).OfType<string>()
                .Select(ProceduralGraph.ParameterId).ToArray();
            Require(named.All(id => definition.Parameters.Any(parameter => parameter.Id == id)), $"{name} misses a value.");
            Require(NodeAvailability.IsUsable(definition, NodePlace.ProceduralMaterial) != ProceduralResourceSchema.IsTextureOnly(kind) &&
                NodeAvailability.IsUsable(definition, NodePlace.ProceduralTexture) != ProceduralResourceSchema.IsMaterialOnly(kind) &&
                NodeAvailability.UsablePlaces(definition).All(place => place is NodePlace.ProceduralTexture or NodePlace.ProceduralMaterial),
                $"{name} is usable in the wrong places.");
            // The stack and the nodes use the same words.
            Require(Enumerable.Range(0, 12).Select(index => ProceduralResourceSchema.PixelParameterName((int)kind, index)).OfType<string>()
                .All(value => definition.Parameters.Single(parameter => parameter.Id == ProceduralGraph.ParameterId(value)).DisplayNameKey is not { } key ||
                    key == ProceduralResourceSchema.PixelLabelKey(kind, value)), $"{name} has another label in the stack.");
            // A node without saved values is the operator as the palette adds it.
            var material = Node(ProceduralResourceSchema.IsTextureOnly(kind) ? "ProceduralTexture" : "ProceduralMaterial");
            var fresh = ProceduralResourceSchema.CreatePixel(kind, 0);
            var child = ProceduralPixelGraph.FromRecipe(new() { Operations = [fresh], OutputRegister = 1 }, material.Id);
            child = child with { Nodes = child.Nodes.Select(node => node with { Parameters = null }).ToArray() };
            var read = ProceduralPixelGraph.ToRecipe(material.Kind, child, null).Operations.Single();
            Require(read.Values.SequenceEqual(fresh.Values) && read.Seed == fresh.Seed && read.ParameterName == fresh.ParameterName &&
                read.ParameterWidth == fresh.ParameterWidth, $"The defaults of the image node '{name}' differ from a new stage's.");
        }
    }

    private static ProceduralRecipe Mixed()
    {
        var noise = ProceduralResourceSchema.CreatePixel(ProceduralResourceSchema.NoiseKind, 0) with { Mode = NoiseCard.Fbm, Seed = 3_000_000_000, Name = "Clouds" };
        var tint = ProceduralResourceSchema.CreatePixel(38, 0) with { ParameterName = "Tint", ParameterWidth = 3 };
        var compose = ProceduralResourceSchema.WithPixelInput(ProceduralResourceSchema.WithPixelInput(
            ProceduralResourceSchema.CreatePixel(42, 1) with { InputB = 2 }, 2, 0), 3, 1);
        return new()
        {
            Operations = [noise, tint, compose, ProceduralResourceSchema.CreatePixel(29, 3) with { InputB = 1 }, ProceduralResourceSchema.CreatePixel(2, 0)],
            OutputRegister = 4, Resolution = 512, Blend = "additive", Emission = 1.5f, DoubleSided = false,
            OutputChannels = [new() { Register = 3, Channel = 2 }, new() { Constant = -.5f }, new() { Register = 1, Channel = 1 }, new() { Constant = 1 }]
        };
    }

    private static string Text(ProceduralRecipe recipe) => ProceduralResourceSchema.Encode(recipe);

    private static void RoundTrip()
    {
        var recipe = Mixed();
        var node = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe);
        Require(Text(ProceduralResourceSchema.ReadEffective(node)) == Text(recipe), "A recipe must survive its graph, unused stages included.");
        GraphValidator.ValidateDocument(new GraphSnapshot([node], []));
        var saved = JsonSerializer.Deserialize<GraphNodeSnapshot>(JsonSerializer.Serialize(node))!;
        Require(Text(ProceduralResourceSchema.ReadEffective(saved)) == Text(recipe), "The graph must survive a file.");
        // Positions and comments stay when a stage is edited.
        var moved = node with { ChildGraph = node.ChildGraph! with
        {
            Nodes = [.. node.ChildGraph!.Nodes.Select(item => item with { X = item.X + 7 }), Node("Comment")]
        } };
        var edited = ProceduralPixelGraph.WithRecipe(moved, recipe with { Emission = 2 });
        Require(edited.ChildGraph!.Nodes.Count == moved.ChildGraph!.Nodes.Count && moved.ChildGraph.Nodes.All(item =>
            edited.ChildGraph.Nodes.Any(other => other.Id == item.Id && other.X == item.X && other.Y == item.Y)),
            "An edit must keep the nodes, their positions and the comments.");
    }

    private static void OrderComesFromWires()
    {
        var node = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), Mixed());
        var expected = Program(node);
        var random = new Random(114);
        for (var i = 0; i < 20; i++)
        {
            var child = node.ChildGraph!;
            var shuffled = node with { ChildGraph = child with
            {
                Nodes = child.Nodes.OrderBy(_ => random.Next()).ToArray(), Connections = child.Connections.OrderBy(_ => random.Next()).ToArray()
            } };
            Require(Program(shuffled) == expected, "The saved order of nodes and wires must not change the program.");
        }
    }

    private static void BadGraphs()
    {
        var node = ProceduralPixelGraph.WithRecipe(Node("ProceduralTexture"), new()
        { Operations = [ProceduralResourceSchema.CreatePixel(25, 0), ProceduralResourceSchema.CreatePixel(25, 1)], OutputRegister = 2 });
        var child = node.ChildGraph!;
        GraphNodeSnapshot With(GraphSnapshot graph) => node with { ChildGraph = graph };
        var (first, second, result) = (child.Nodes[0], child.Nodes[1], child.Nodes[2]);
        Rejected(() => ProceduralResourceSchema.ReadEffective(With(child with
            { Connections = [.. child.Connections, new(second.Id, first.Id, "a", "value")] })), "wired in a circle", "A cycle");
        Rejected(() => ProceduralResourceSchema.ReadEffective(With(child with { Nodes = [first, second] })), "one Image Result", "A graph without a result");
        Rejected(() => ProceduralResourceSchema.ReadEffective(With(child with
            { Connections = child.Connections.Where(edge => edge.TargetNodeId != result.Id).ToArray() })), "Wire an image node", "A result without a colour");
        var reroute = Node("Reroute");
        Rejected(() => ProceduralResourceSchema.ReadEffective(With(child with { Nodes = [.. child.Nodes, reroute],
            Connections = [child.Connections[0], new(reroute.Id, result.Id, "color", "value")] })), "cannot be used", "A node the compiler cannot read yet");
        Rejected(() => ProceduralResourceSchema.ReadEffective(node with { Parameters =
            [new(ProceduralGraph.StateParameter, "string", JsonSerializer.SerializeToElement("{}"))] }), "make it again as a new node", "A saved stage list");
        // #357: the noises from before the Noise card, saved by name or by id.
        foreach (var old in new[] { "ImageFractal", "89e9b18d-9ea2-48c0-bb26-a8910000000f" })
            Rejected(() => ProceduralResourceSchema.ReadEffective(With(child with { Nodes = [first with { Kind = new(old) }, second, result] })),
                "Put a Noise or Curl Noise in its place", "An old noise");
        // #343: opaque and masked. The cutoff is saved for a masked material, or when it is not the default.
        foreach (var (blend, cutoff, saved, number) in new[] { ("alpha", .5f, false, 0u), ("opaque", .5f, false, 2u), ("opaque", .25f, true, 2u), ("masked", .25f, true, 3u) })
        {
            var solid = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), new ProceduralRecipe
                { Operations = [ProceduralResourceSchema.CreatePixel(1, 0)], OutputRegister = 1, Blend = blend, Cutoff = cutoff });
            Require(solid.Parameters!.Any(parameter => parameter.Id == "cutoff") == saved, $"{blend}: the cutoff is saved only when it says something.");
            var read = ProceduralResourceSchema.ReadEffective(solid);
            Require(read.Blend == blend && read.Cutoff == cutoff, $"{blend}: the blending and the cutoff come back.");
            var bytes = Convert.FromBase64String(ProceduralDefinitionWriter.Encode("ProceduralMaterial", ProceduralPixelCompilation.Compile(read), solid,
                Array.Empty<GraphConnectionSnapshot>().ToLookup(edge => edge.TargetNodeId)));
            Require(BitConverter.ToUInt32(bytes, 16) == number && BitConverter.ToSingle(bytes, 28) == (blend == "masked" ? cutoff : 0), $"{blend}: the header of the compiled material.");
        }
        Rejected(() => ProceduralResourceSchema.ReadEffective(ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), new ProceduralRecipe
            { Operations = [ProceduralResourceSchema.CreatePixel(1, 0)], OutputRegister = 1, Blend = "masked", Cutoff = 1.5f })), "supported limits", "A cutoff above 1");
        // #342: the blending saved on a renderer card.
        foreach (var (kind, id, value) in new (string, string, object)[] { ("CpuParticleSpriteDraw", "blendMode", "Alpha"),
            ("GpuParticleRibbonRenderer", "additive", false) })
        {
            var card = Node(kind);
            card = card with { Parameters = [.. card.Parameters ?? [], new(id, "string", JsonSerializer.SerializeToElement(value))] };
            Rejected(() => ProceduralGraph.Complete(new([card], [])), "choose the blending in its material", "A card with a saved blending");
        }
    }

    // Never edited, so saved without a graph: the document opens with the default one and compiles to the same program.
    private static void SavedWithoutGraph()
    {
        foreach (var kind in new[] { "ProceduralTexture", "ProceduralMaterial" })
        {
            var plain = Node(kind) with { ChildGraph = null };
            var group = Node("GraphGroup") with { ChildGraph = new GraphSnapshot([plain], []) };
            var completed = ProceduralGraph.Complete(new GraphSnapshot([group], []));
            GraphValidator.ValidateDocument(completed);
            Require(ReferenceEquals(completed, ProceduralGraph.Complete(completed)), "A complete document must stay as it is.");
            var node = completed.Nodes[0].ChildGraph!.Nodes[0];
            Require(GraphSnapshot.ContentEquals(completed, ProceduralGraph.Complete(new GraphSnapshot([group], []))), "Default node ids must be the same each time.");
            Require(Program(node) == Program(plain), "The default graph must compile to the default program.");
        }
    }

    private static void Editing()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var material = graph.CreateNode(new GraphNodeKind("ProceduralMaterial"), 0, 0);
        var value = graph.CreateNode(GraphNodeKind.Float, -300, 0);
        Require(!material.IsGraphGroup && material.HasInlineWorkspace, "The card editor stays the node's editor.");
        var recipe = ProceduralResourceSchema.MaterialPreset(ProceduralResourceSchema.DistortionRingPreset);
        graph.ApplyProceduralRecipe(material, recipe);
        var ring = recipe.Operations[1].Id;
        var pin = ProceduralResourceSchema.ScalarPort(ring, 0);
        string[] Pins() => graph.GetNode(material.Id).Definition.InputPorts!.Select(port => port.Id)
            .Where(port => ProceduralResourceSchema.TryParseScalarPort(port, out _, out _)).ToArray();
        Require(Pins().Length == 0 && !graph.TryConnectNodes(value, material, out _, targetPortId: pin), "A value must not be a pin before it is exposed.");
        void Expose(uint exposed) => graph.ApplyProceduralRecipe(graph.GetNode(material.Id), recipe with
        {
            Operations = recipe.Operations.Select(op => op.Id == ring ? op with { Exposed = exposed } : op).ToArray()
        });
        Expose(0b101);
        Require(Pins() is [var radius, var strength] && radius == pin && strength == ProceduralResourceSchema.ScalarPort(ring, 2),
            "Only the exposed values must be pins.");
        material = graph.GetNode(material.Id);
        Require(graph.TryConnectNodes(value, material, out var problem, targetPortId: pin), problem ?? "The pin must take a wire.");
        var before = graph.CreateSnapshot();
        Expose(0b100);
        Require(graph.Connections.Count == 0 && Pins().Length == 1, "Hiding a pin must remove its wire.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo must bring the pin and its wire back.");
        graph.ApplyProceduralRecipe(graph.GetNode(material.Id), ProceduralResourceSchema.Default("ProceduralMaterial") with { Emission = 3 });
        Require(graph.Connections.Count == 0 && ProceduralResourceSchema.ReadEffective(graph.CreateSnapshot().Nodes.Single(node => node.Id == material.Id)).Emission == 3,
            "Removing a stage must remove the wires to its pins.");
        Require(graph.History.Undo() && GraphSnapshot.ContentEquals(before, graph.CreateSnapshot()), "One undo must restore the stages, values and wires.");
        Require(graph.History.Redo() && graph.Connections.Count == 0, "Redo must apply the edit again.");
    }

    private static void Copies()
    {
        var recipe = ProceduralResourceSchema.MaterialPreset(ProceduralResourceSchema.DistortionRingPreset);
        recipe = recipe with { Operations = recipe.Operations.Select((op, index) => index == 1 ? op with { Exposed = 1 << 2 } : op).ToArray() };
        var material = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), recipe, ownStages: false);
        Require(ProceduralResourceSchema.ReadEffective(material).Operations.Select(op => op.Exposed).SequenceEqual(recipe.Operations.Select(op => op.Exposed)), "The graph must keep what is exposed.");
        var value = Node("Float");
        var pin = ProceduralResourceSchema.ScalarPort(ProceduralPixelGraph.StageId(material.Id, recipe.Operations[1].Id), 2);
        var source = new GraphSnapshot([value, material], [new(value.Id, material.Id, pin, null)]);
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.InitializeFromSnapshot(source);
        graph.PasteSnapshot(source, 0, 600);
        var pasted = graph.CreateSnapshot();
        GraphValidator.ValidateDocument(pasted);
        var copy = pasted.Nodes.Last(node => ProceduralGraph.IsOwner(node.Kind));
        var wire = pasted.Connections.Single(edge => edge.TargetNodeId == copy.Id);
        Require(copy.Id != material.Id && wire.TargetPortId != pin &&
            SpawnableGroupSchema.Effective(GraphNodeDefinition.Find(copy.Kind)!, copy.ChildGraph).InputPorts!.Any(port => port.Id == wire.TargetPortId),
            "The wire of a copy must go to the copy's own pin.");
        Require(Program(copy) == Program(material), "A copy must compile to the same program.");
        Require(GraphSnapshot.EquivalentIgnoringIds(source, source with
        {
            Nodes = [pasted.Nodes.Single(node => node.Id == wire.SourceNodeId) with { X = value.X, Y = value.Y }, copy with { X = material.X, Y = material.Y }],
            Connections = [wire]
        }), "A copy must equal its original apart from ids.");
        // Renderer links name a particle parameter by its link id. A copy keeps it, so a particle keeps its links when it
        // is wired to the copy, also when only the material was pasted.
        var linked = ProceduralPixelGraph.WithRecipe(Node("ProceduralMaterial"), new()
            { Operations = [ProceduralResourceSchema.CreatePixel(38, 0)], OutputRegister = 1 });
        var link = ParticleMaterialBindings.Parameters(ProceduralResourceSchema.ReadEffective(linked)).Single().Id;
        Require(link == linked.ChildGraph!.Nodes[0].Id, "A new particle parameter is linked by its own id.");
        graph.PasteSnapshot(new GraphSnapshot([linked], []), 0, 900);
        var linkedCopy = graph.CreateSnapshot().Nodes[^1];
        Require(linkedCopy.ChildGraph!.Nodes[0].Id != link &&
            ParticleMaterialBindings.Parameters(ProceduralResourceSchema.ReadEffective(linkedCopy)).Single().Id == link,
            "A pasted material must keep the renderer links to its parameters.");
        var renamed = ProceduralPixelGraph.WithRecipe(linkedCopy, ProceduralResourceSchema.ReadEffective(linkedCopy) with { Emission = 2 });
        Require(ParticleMaterialBindings.Parameters(ProceduralResourceSchema.ReadEffective(renamed)).Single().Id == link, "An edit must keep the link id.");
    }

    // A node kind this version does not know, inside an image graph: the file opens, keeps it, and the error names it.
    private static void MissingNode()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        graph.CreateNode(new GraphNodeKind("ProceduralTexture"), 0, 0);
        using var stream = new MemoryStream();
        new ProjectFileService().SaveAsync(stream, graph).GetAwaiter().GetResult();
        var text = System.Text.Encoding.UTF8.GetString(stream.ToArray()).Replace("image.invert(", "unknown('11400000-0000-4000-8000-0000000000aa', ", StringComparison.Ordinal);
        using var changed = new MemoryStream(System.Text.Encoding.UTF8.GetBytes(text));
        var loaded = ProjectDocumentReader.LoadAsync(changed).GetAwaiter().GetResult().Graph;
        var kept = loaded.Nodes.Single().ChildGraph!.Nodes.Single(node => node.Kind.Value.StartsWith("11400000", StringComparison.Ordinal));
        Require(UnknownNodes.IsUnknown(kept.Kind), "An unknown image node must stay in the graph.");
        Rejected(() => SpawnableGroupPackage.Compile(loaded), "unknown node", "Compiling an unknown image node");
        // The editor still shows the document: the node keeps its fixed pins and has no stage pins.
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(loaded);
        Require(workspace.Nodes.Single().Definition.OutputPorts!.Count == 1, "A document with an unknown image node must open in the editor.");
    }
}
