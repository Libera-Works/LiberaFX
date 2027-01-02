using System.Text.Json;
using System.Text.RegularExpressions;
using Avalonia.Threading;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #121 (docs/design/node-availability.md): node definitions say where they are usable; the menus, the
// placement check, paste, the compilers, MCP and the generated docs all read that data.
internal static class NodeAvailabilityTests
{
    private static readonly HashSet<string> Plumbing = new(StringComparer.Ordinal)
    {
        "Comment", "GraphGroup", "Reroute", "NamedRerouteDeclaration", "NamedRerouteUsage"
    };

    // Every shipped node file loads: a duplicate type UUID or qualified name is dropped with only a load warning, which
    // once hid Engine Texture behind Collide Scene Depth (same UUID).
    private static void VerifyShippedDefinitionsLoad()
    {
        if (GraphNodeDefinition.LoadWarnings.Count > 0)
            throw new InvalidOperationException("Node definitions failed to load: " + string.Join("; ", GraphNodeDefinition.LoadWarnings));
        var directory = Path.Combine(AppContext.BaseDirectory, "Assets", "Nodes");
        var loaded = GraphNodeDefinition.All.Select(item => item.TypeName).ToHashSet(StringComparer.Ordinal);
        var orders = new Dictionary<int, string>();
        foreach (var path in Directory.EnumerateFiles(directory, "*.json"))
        {
            if (Path.GetFileName(path).Equals("nodes.json", StringComparison.OrdinalIgnoreCase)) continue;
            using var document = JsonDocument.Parse(File.ReadAllText(path));
            if (!document.RootElement.TryGetProperty("kind", out var kind)) continue;
            if (!loaded.Contains(kind.GetString()!))
                throw new InvalidOperationException($"{Path.GetFileName(path)} did not load as a node definition.");
            // The file is the one place that says what a node is called and where it stands in the lists (#648).
            if (kind.GetString() != Path.GetFileNameWithoutExtension(path))
                throw new InvalidOperationException($"{Path.GetFileName(path)} holds the node {kind.GetString()}: a file has the name of its node.");
            if (document.RootElement.TryGetProperty("order", out var order) && !orders.TryAdd(order.GetInt32(), kind.GetString()!))
                throw new InvalidOperationException($"{kind.GetString()} and {orders[order.GetInt32()]} both have the order {order.GetInt32()}. Take a number between two others.");
        }
    }

    public static void Run()
    {
        VerifyShippedDefinitionsLoad();
        VerifyWords();
        VerifyFormat();
        VerifyDefinitionsAgreeWithTypes();
        var world = World.Create();
        VerifyMenus(world);
        VerifyPasteAndCompile(world);
        VerifyPhasesInStages();
        VerifyWireTypes(world);
        VerifyMcp(world);
        VerifyGpuCompilerAgrees(world);
        VerifyDocs();
        VerifySamples();
        Console.WriteLine("Node availability: places format, type rule, menus per place, paste red frame, compile errors, " +
                          "wire types, MCP catalog, GPU compiler agreement, generated docs and samples passed.");
    }

    // #648: what the rest of the program asks a node stands in its file, and a word that the loader does not know is an error and not nothing.
    private static void VerifyWords()
    {
        var folder = Directory.CreateTempSubdirectory("liberafx-words-").FullName;
        try
        {
            string Load(string words, string output = "", string value = "")
            {
                File.WriteAllText(Path.Combine(folder, "Card.json"), $$"""
                    { "schemaVersion": 1, "typeId": "{{Guid.NewGuid():D}}", "namespace": "Words", "kind": "Card{{Guid.NewGuid():N}}", "name": "Card", "group": "Words",
                      "portType": "Float", "portCategory": "Parameter", {{words}}
                      "inputPorts": [{ "id": "matrix", "name": "Matrix" }, { "id": "go", "name": "Go", "portType": "Signal", "category": "Signal" }],
                      "outputPorts": [{ "id": "value", "name": "Value"{{output}} }],
                      "parameters": [{ "id": "follow", "name": "Follow", "type": "bool", "defaultValue": true{{value}} }] }
                    """);
                var loaded = GraphNodeDefinition.LoadDirectory(folder, out var warnings);
                _loaded = loaded.SingleOrDefault();
                return string.Join("; ", warnings);
            }
            void Refused(string expected, string words, string output = "", string value = "")
            {
                var said = Load(words, output, value);
                Require(_loaded is null && said == "Card.json: " + expected, $"{words}{output}{value}: {said}");
            }

            Require(Load("\"draws\": null, \"space\": \"emitter\", \"spaceUnlessWired\": \"matrix\", \"births\": \"finite\", \"birthsWhen\": { \"parameter\": \"follow\", \"equals\": true }, \"size\": [10, 20],",
                    ", \"passes\": [\"go\"], \"space\": \"world\"", ", \"gives\": \"pointSet\"") == "" &&
                _loaded!.Roles is { Space: "emitter", SpaceUnlessWired: "matrix", Births: "finite", BirthsWhen.Parameter: "follow", Size: (10, 20), Draws: null } &&
                _loaded.OutputPorts![0] is { Space: "world", Passes: ["go"] } && _loaded.Parameters[0].Gives == "pointSet" && _loaded.IsListed && !_loaded.IsInternalRuntime,
                "The words of a node do not arrive.");
            Require(Load("") == "" && ReferenceEquals(_loaded!.Roles, NodeRoles.None), "A node without words has a role.");
            Refused("Unknown word 'birth'. Did you mean births?", "\"birth\": \"finite\",");
            Refused("Unknown word 'pases' in outputPorts[0]. Did you mean passes?", "", ", \"pases\": []");
            Refused("Unknown word 'nothingLikeIt' in parameters[0].", "", "", ", \"nothingLikeIt\": 1");
            Refused("Unknown word 'equal' in birthsWhen. Did you mean equals?", "\"births\": \"finite\", \"birthsWhen\": { \"parameter\": \"follow\", \"equal\": true },");
            Refused("\"births\" cannot be 'finit'. It is one of endless, onSignal, finite. Did you mean finite?", "\"births\": \"finit\",");
            Refused("The node has no input 'matrx'. Did you mean matrix?", "", ", \"passes\": [\"matrx\"]");
            Refused("The node has no value 'folow'.", "\"space\": \"effect\", \"spaceWhen\": { \"parameter\": \"folow\", \"equals\": true },");
            Refused("The input 'matrix' is no Signal, so none of it \"passes\" on.", "", ", \"passes\": [\"matrix\"]");
            Refused("The value 'follow' of the type 'bool' is never \"true\" (spaceWhen).", "\"space\": \"effect\", \"spaceWhen\": { \"parameter\": \"follow\", \"equals\": \"true\" },");
            const string how = " }, { \"id\": \"how\", \"name\": \"How\", \"type\": \"string\", \"defaultValue\": \"once\", \"editor\": { \"kind\": \"choices\", \"choices\": [{ \"value\": \"once\", \"name\": \"Once\" }, { \"value\": \"always\", \"name\": \"Always\" }] }";
            Refused("The value 'how' is never \"onc\" (birthsWhen). It is one of once, always. Did you mean once?", "\"births\": \"finite\", \"birthsWhen\": { \"parameter\": \"how\", \"equals\": \"onc\" },", "", how);
            Refused("The value 'how' is never \"allways\" (birthsWhen). It is one of once, always. Did you mean always?", "\"births\": \"finite\", \"birthsWhen\": { \"parameter\": \"how\", \"equals\": [\"once\", \"allways\"] },", "", how);
            Require(Load("\"births\": \"finite\", \"birthsWhen\": { \"parameter\": \"how\", \"notEquals\": \"always\" },", "", how) == "", "A condition on a choice is taken.");
            Refused("Only a renderer \"draws\".", "\"draws\": \"sprite\",");
            Refused("\"draws\" is for the standard renderers. A project's own has \"renderer\".", "\"draws\": \"sprite\", \"rendererTarget\": \"Cpu\", \"renderer\": \"studio.renderers.words/Card\", \"renderGraph\": { \"outputs\": [{ \"id\": \"position\", \"name\": \"Position\", \"portType\": \"FloatX3\", \"space\": \"Position\", \"default\": { \"particle\": \"position\" } }] },");
            Require(Load("", "", " }, { \"id\": \"set\", \"name\": \"Set\", \"type\": \"string\", \"defaultValue\": \"\", \"editor\": { \"kind\": \"pointSet\" }") == "" &&
                _loaded!.Parameters[1] is { Names: "pointSet", Editor: { Control: "choices", Typed: false } }, "The name of a thing is not a list.");
            Require(Load("", "", " }, { \"id\": \"set\", \"name\": \"Set\", \"type\": \"string\", \"defaultValue\": \"\", \"editor\": { \"kind\": \"field\", \"typed\": true }") == "" &&
                _loaded!.Parameters[1] is { Names: "field", Editor.Control: null }, "A typed name is not a text.");
            Refused("The name of a thing is a string, not 'bool'.", "", "", ", \"editor\": { \"kind\": \"pointSet\" }");
            Refused("Only the name of a thing can be \"typed\": pointSet, field, topology, attribute, pointAttribute, variable, system, event.", "", "", ", \"editor\": { \"kind\": \"radio\", \"typed\": true }");
            Refused("Only a standard node can be \"internal\" or a \"sink\".", "\"internal\": true,");
        }
        finally { Directory.Delete(folder, true); }

        // Which cards read a Point Set or a Field follows from what their values name, and from where they stand.
        static string Kinds(Func<GraphNodeKind, bool> question) => string.Join(" ", GraphNodeDefinition.Core.Where(item => question(item.Kind)).Select(item => item.Kind.Value).Order(StringComparer.Ordinal));
        Require(Kinds(NamedThings.ReadsPointSet) == "BurstPerEvent EmitFromShape EventOfParticle PointSet PointSetCount PointSetCurveFollow PointSetCurveSample PointSetInfo PointSetRead PointSetReadAttribute PointSetSample",
            $"Read a Point Set: {Kinds(NamedThings.ReadsPointSet)}");
        Require(Kinds(NamedThings.ReadsField) == "CollideField CpuParticleWorldField", $"Read a Field: {Kinds(NamedThings.ReadsField)}");
        static string Gives(string thing) => Kinds(kind => NamedThings.Gives(kind, thing));
        Require(Gives(NamedThings.Field) == "WorldFieldCarry WorldFieldCollectExternal WorldFieldCollectFields WorldFieldCollectFluids WorldFieldCollectParticles WorldFieldComposite WorldFieldDerived WorldFieldGather " +
            "WorldFieldLineVelocity WorldFieldProcedural WorldFieldPublishAttractor WorldFieldSceneDepth WorldFieldSdf WorldFieldSimulation", $"Give a Field: {Gives(NamedThings.Field)}");
        Require($"{Gives(NamedThings.PointSet)} {Gives(NamedThings.Topology)} {Gives(NamedThings.Variable)} {Gives(NamedThings.Event)}" == "PointSetOutput TopologyOutput Variable CpuParticleEmitEvent",
            "A card does not say that it gives a name.");
        Require(Kinds(kind => LiberaFx.Converter.Cpu.WorldFieldTable.IsLocalKind(kind.Value)) == "WorldFieldCarry WorldFieldCollectParticles WorldFieldComposite WorldFieldDerived WorldFieldGather " +
            "WorldFieldLineVelocity WorldFieldProcedural WorldFieldPublishAttractor WorldFieldSdf", "The Fields of a Local Field graph.");

        // The roles of a card: what it draws, what it collects, and whether it stands for a resource of the engine.
        foreach (var drawing in NodeRoles.Drawings)
        {
            var cpu = RendererDrawings.Card(drawing, gpu: false);
            Require(RendererDrawings.Is(cpu.Kind, drawing, gpu: false) && (drawing == RendererDrawings.RadialBlur ? RendererDrawings.OnGpu(cpu.Kind) is null :
                RendererDrawings.OnGpu(cpu.Kind) == RendererDrawings.Card(drawing, gpu: true).Kind), $"The renderers that draw {drawing}.");
        }
        // A GPU renderer in a CPU particle, as a damaged file can have it, is refused before the draws are made. In a GPU Particle it stays.
        foreach (var drawing in NodeRoles.Drawings.Where(drawing => drawing != RendererDrawings.RadialBlur))
        {
            var system = ValueLogicTests.Node("CpuParticle");
            var (child, card) = (CpuParticleSchema.CreateChild(system.Kind), FinishFixtures.Node(RendererDrawings.Card(drawing, gpu: true).TypeName));
            if (CpuParticleSchema.HasChild(card.Kind)) card = card with { ChildGraph = CpuParticleSchema.CreateChild(card.Kind) };
            var document = new GraphSnapshot([system with { ChildGraph = child with { Nodes = [.. child.Nodes, card] } }], []);
            string Said(GraphSnapshot graph)
            {
                try { LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(graph); }
                catch (InvalidDataException error) { return error.Message; }
                return "";
            }
            var said = Said(document);
            var instead = RendererDrawings.Card(drawing, gpu: false).Card(RendererCardContext.CpuParticle)!.Name;
            Require(said == $"'{card.Name}' in the CPU Particle '{system.Name}' draws only GPU particles. Take a {instead} instead." &&
                instead == $"CPU {char.ToUpperInvariant(drawing[0])}{drawing[1..]} Renderer",
                $"A GPU renderer that draws {drawing} in a CPU particle: {said}");
            CpuParticleSchema.RefuseGpuRenderers(new([FinishFixtures.Node("GpuParticle") with { ChildGraph = new([card], []) }], []));
            Require(Said(new([new(Guid.NewGuid(), GraphNodeKind.SpawnableGroup, "Inside", 0, 0, "Signal", GraphPortCategory.Signal, ChildGraph: document)], [])) == said, $"The same in a Spawnable Group: {drawing}.");
            if (drawing == RendererDrawings.Ribbon) GraphValidator.ValidateDocument(document); // it opened before, and the author has to be able to change the card
            var onGpu = document with { Nodes = [.. document.Nodes.Select(node => node with { Parameters = [new(RunsOnSetting.ParameterId, RunsOnSetting.ParameterType, System.Text.Json.JsonSerializer.SerializeToElement(RunsOnSetting.Gpu))] })] };
            Require(!Said(onGpu).Contains("draws only GPU particles", StringComparison.Ordinal), $"A particle that runs on the GPU takes a GPU renderer: {drawing}.");
        }
        LiberaFx.Converter.Cpu.SpawnableGroupPackage.Compile(LiberaFx.Services.Assets.BundledSamples.Open("GpuRibbonDust")); // its Ribbon card runs on the GPU with its particle
        Require(GraphNodeDefinition.Core.All(item => (item.Roles.Draws is null) == !item.IsParticleRenderer), "A standard renderer does not say what it draws.");
        Require(Kinds(EngineCards.Is) == "EngineMaterial EngineModel EngineTexture" && Kinds(EngineCards.IsMaterial) == "EngineMaterial" && Kinds(EngineCards.IsModel) == "EngineModel" &&
            Kinds(EngineCards.IsTexture) == "EngineTexture", $"From the engine: {Kinds(EngineCards.Is)}");
        Require(string.Join(" ", NodeRoles.Collections.Select(word => Kinds(kind => FieldCollections.Of(kind) == word))) ==
            "WorldFieldCollectParticles WorldFieldCollectFluids WorldFieldCollectFields WorldFieldCollectExternal", "What the cards of the World Field collect.");
    }
    private static GraphNodeDefinition? _loaded;

    private static void VerifyFormat()
    {
        static NodePlaces Parse(string json)
        {
            using var document = JsonDocument.Parse("{\"places\":" + json + "}");
            return NodePlaces.Parse(document.RootElement.GetProperty("places").Clone());
        }

        Require(NodePlaces.Parse(default).Equals(NodePlaces.Default), "An absent places field must mean the default places.");
        foreach (var place in Enum.GetValues<NodePlace>())
        {
            var expected = place is NodePlace.Effect or NodePlace.Spawnable or NodePlace.Emission or NodePlace.CpuSpawn or NodePlace.CpuUpdate or
                NodePlace.CpuRender or NodePlace.CustomTopology or NodePlace.PointAttributes or NodePlace.PreviewMotion or NodePlace.Field or NodePlace.LocalField;
            Require(NodePlaces.Default.IsUsable(place) == expected, $"Default places disagree for {place}.");
        }
        var places = Parse("{ \"default\": \"usable\", \"gpuRender\": \"usable\", \"cpuRender\": \"unusable\", \"field\": \"lowered\" }");
        Require(places.Use(NodePlace.GpuRender) == PlaceUse.Usable && places.Use(NodePlace.CpuRender) == PlaceUse.Unusable &&
                places.Use(NodePlace.Field) == PlaceUse.Lowered && places.IsUsable(NodePlace.Field) &&
                places.Use(NodePlace.Effect) == PlaceUse.Usable && places.Use(NodePlace.Topology) == PlaceUse.Unusable,
            "Groups must apply first and single places override them; lowered counts as usable.");
        Require(Parse(JsonSerializer.Serialize(places.ToJson())).Equals(places), "Places must round-trip through JSON.");
        var stages = Parse("{ \"cpuSpawn\": \"unusable\", \"default\": \"usable\", \"gpuStage\": \"usable\" }");
        Require(!stages.IsUsable(NodePlace.CpuSpawn) && stages.IsUsable(NodePlace.CpuUpdate) && stages.IsUsable(NodePlace.GpuSpawn) && stages.IsUsable(NodePlace.GpuUpdate) &&
            stages.ToJson().Keys.Order(StringComparer.Ordinal).SequenceEqual(["cpuSpawn", "default", "gpuStage"]), "cpuStage and gpuStage are both stages; one stage overrides them (#360).");
        Require(Parse("{ \"all\": \"usable\" }").Equals(NodePlaces.All), "'all' must cover every place.");
        foreach (var bad in new[] { "[]", "{ \"cpu\": \"usable\" }", "{ \"effect\": \"maybe\" }", "{ \"effect\": \"unusable\" }", "{}",
                     "{ \"effect\": \"usable\", \"effect\": \"usable\" }" })
        {
            var refused = false;
            try { Parse(bad); }
            catch (InvalidDataException) { refused = true; }
            Require(refused, $"Places {bad} must be refused.");
        }
    }

    // The data never marks a node usable where its value types cannot flow (no Signals in Render Graphs, only GPU
    // value types in a GPU Render Graph), so tools that read only the JSON (docs) agree with the editor.
    private static void VerifyDefinitionsAgreeWithTypes()
    {
        var wrong = new List<string>();
        foreach (var definition in GraphNodeDefinition.AuthoringCore.Concat(GraphNodeDefinition.Core).Distinct())
        {
            if (Plumbing.Contains(definition.Kind.Value) || definition.Group == "Group boundary") continue;
            foreach (var place in Enum.GetValues<NodePlace>())
            {
                if (definition.Places.IsUsable(place) && NodeAvailability.UncarriedType(definition, place) is { } type)
                    wrong.Add($"{definition.Kind.Value}\t{NodePlaces.Id(place)}\t{type}");
            }
        }
        Require(wrong.Count == 0, "Node places mark nodes usable where their value types cannot flow:\n" + string.Join("\n", wrong));
        // #360: Particle Stage Input is offered in a kernel although a GPU particle has no Location; reading that pin is the error.
        Require(NodeAvailability.IsUsable(GraphNodeDefinition.Find(new("CpuParticleAttributesInput"))!, NodePlace.GpuUpdate), "Particle Stage Input is offered in a kernel's group.");
    }

    private static void VerifyMenus(World world)
    {
        var graph = world.Workspace;
        foreach (var (place, path) in world.Places)
        {
            graph.EnterScopeGraph(path);
            Require(graph.CurrentPlace == place, $"The graph at {place} reports {graph.CurrentPlace}.");
            var menu = graph.CreatableNodeKinds();
            foreach (var kind in menu)
            {
                var definition = graph.AvailableNodeDefinitions.FirstOrDefault(item => item.Kind == kind) ?? GraphNodeDefinition.Find(kind);
                Require(definition is null || NodeAvailability.IsUsable(definition, place),
                    $"The {place} menu offers {kind}, which is not usable there.");
            }
            // Every usable leaf node is offered (structural rules only restrict containers, contexts and boundaries;
            // Ribbon Facing needs a ribbon, and the renderers of this world are others: RenderGraphOrientationTests.Groups).
            foreach (var definition in GraphNodeDefinition.AuthoringCore.Where(definition =>
                         NodeAvailability.IsUsable(definition, place) && IsLeaf(definition) &&
                         !(place is NodePlace.CpuRender or NodePlace.GpuRender && RenderGraphSchema.IsRibbonOnly(definition.Kind))))
            {
                Require(menu.Contains(definition.Kind), $"The {place} menu misses {definition.TypeName}.");
            }
        }

        bool Offers(NodePlace place, string kind)
        {
            graph.EnterScopeGraph(world.Places[place]);
            return graph.CreatableNodeKinds().Contains(new GraphNodeKind(kind));
        }
        Require(Offers(NodePlace.GpuRender, "Sin") && !Offers(NodePlace.GpuRender, "DebugText") &&
                !Offers(NodePlace.GpuRender, "EmitterRate") && !Offers(NodePlace.GpuRender, "CpuParticle"),
            "The GPU Render Graph menu must offer GPU math only.");
        Require(Offers(NodePlace.CpuRender, "Noise") || Offers(NodePlace.CpuRender, "Add"), "The CPU Render Graph menu lost its math.");
        Require(!Offers(NodePlace.CpuRender, "OnStart") && !Offers(NodePlace.CpuRender, "DebugText"),
            "Render Graphs must not offer Signal or preview-only nodes.");
        Require(Offers(NodePlace.CpuUpdate, "CpuParticleAge") && !Offers(NodePlace.Effect, "CpuParticleAge"),
            "CPU stage nodes belong to CPU stages only.");
        foreach (var kind in new[] { "Variable", "SetVariable", "ReadVariable", "CpuParticlePathPosition" })
            Require(Offers(NodePlace.CpuUpdate, kind) && !Offers(NodePlace.CpuSpawn, kind), $"{kind} belongs to the Update stage only (#360).");
        Require(Offers(NodePlace.Spawnable, "LifeTime") && Offers(NodePlace.Effect, "LifeTime") && !Offers(NodePlace.CpuUpdate, "LifeTime"),
            "Life Time belongs to the effect root and to Spawnable Groups.");
        Require(Offers(NodePlace.Emission, "EmitterContext") && !Offers(NodePlace.Effect, "EmitterContext"),
            "Emitter Context belongs to Emission graphs.");
        Require(Offers(NodePlace.Effect, "OwnerMatrix") && Offers(NodePlace.Spawnable, "OwnerMatrix"),
            "Owner Matrix is usable in the effect root and in a Spawnable.");
        Require(Offers(NodePlace.Field, "Add") && Offers(NodePlace.Field, "RandomInt") && !Offers(NodePlace.Field, "Delay") && !Offers(NodePlace.Field, "CpuParticleAge") && Offers(NodePlace.GpuRender, "Add"),
            "World Field menus offer Field nodes and the nodes that give their numbers.");
        // #202: Collect Libera Particles is also Local (this effect's own sources); the other collects stay World.
        Require(Offers(NodePlace.LocalField, "WorldFieldProcedural") && Offers(NodePlace.LocalField, "WorldFieldCollectParticles") &&
                !Offers(NodePlace.LocalField, "WorldFieldCollectFields") && Offers(NodePlace.LocalField, "Add") && !Offers(NodePlace.LocalField, "Delay"),
            "Local Field menus offer the shared Field kinds and the Local Collect only (#120, #202).");
        graph.EnterScopeGraph([]);
    }

    internal static bool IsLeaf(GraphNodeDefinition definition) =>
        !GraphPolymorphism.IsHiddenVariant(definition.Kind) && !CpuParticleSchema.HasChild(definition.Kind) && !Plumbing.Contains(definition.Kind.Value) &&
        definition.Group != "Group boundary" && definition.Kind.Value != RenderGraphSchema.OutputKind &&
        !RenderGraphSchema.IsRenderer(definition.Kind) && !GpuRenderGraph.IsRenderer(definition.Kind) &&
        GraphWorkspaceViewModel.IsLeafNode(definition.Kind);

    private static void VerifyPasteAndCompile(World world)
    {
        var graph = world.Workspace;
        var debug = GraphNodeDefinition.Find(new GraphNodeKind("DebugText"))!;
        var gpuOnlyNot = GraphNodeDefinition.Find(new GraphNodeKind("CpuParticle"))!;
        graph.EnterScopeGraph(world.Places[NodePlace.GpuRender]);

        // A leaf node that is not usable here arrives by paste: it is kept, framed red, with the reason.
        var pasted = Snapshot(debug);
        graph.PasteSnapshot(new GraphSnapshot([pasted], []), 400, 400);
        graph.RefreshTypeDiagnostics();
        var node = graph.Nodes.Single(item => item.Definition.Kind == debug.Kind);
        Require(node.HasDiagnostics && node.DiagnosticText.Contains("Debug", StringComparison.OrdinalIgnoreCase) &&
                node.DiagnosticText.Contains("GPU", StringComparison.Ordinal),
            $"A pasted unusable node must carry the reason: '{node.DiagnosticText}'.");
        Require(graph.TypeProblems.Any(problem => problem.Node == node), "The Problems list must point at the pasted node.");

        // A container is never pasted where it is not usable.
        var refused = false;
        try { graph.PasteSnapshot(new GraphSnapshot([Snapshot(gpuOnlyNot)], []), 500, 500); }
        catch (InvalidOperationException) { refused = true; }
        Require(refused, "A CPU Particle must not be pasted into a GPU Render Graph.");

        // The owner one level up shows that its graph holds an unusable node.
        var root = graph.CreateSnapshot();
        graph.EnterScopeGraph([]);
        graph.RefreshTypeDiagnostics();
        var gpu = graph.Nodes.Single(item => item.Id == world.Places[NodePlace.GpuRender][0]);
        Require(gpu.HasDiagnostics && graph.TypeProblems.Any(problem => problem.Node == gpu),
            "The GPU Particle must show that its graph holds an unusable node.");

        // The compilers refuse it and point at the node.
        var document = graph.CreateSnapshot();
        var problems = NodeAvailability.Problems(document, NodePlace.Effect, []).ToArray();
        Require(problems.Length == 1 && problems[0].Node.Id == node.Id && problems[0].Place == NodePlace.GpuRender,
            "NodeAvailability.Problems must find the pasted node in the GPU Render Graph.");
        RequireNodeError(() => NodeAvailability.RequireUsable(document), node.Id, world.Places[NodePlace.GpuRender]);
        var gpuNode = document.Nodes.Single(item => item.Id == gpu.Id);
        var renderer = gpuNode.ChildGraph!.Nodes.Single(item => item.Id == world.Places[NodePlace.GpuRender][1]);
        RequireNodeError(() => GpuRenderGraph.Compile(renderer, GpuParticleEditorService.ReadState(gpuNode)), node.Id, null);

        // Undo the paste so the remaining checks start clean.
        graph.EnterScopeGraph(world.Places[NodePlace.GpuRender]);
        graph.DeleteNode(graph.Nodes.Single(item => item.Id == node.Id));
        graph.EnterScopeGraph([]);
        Require(!NodeAvailability.Problems(graph.CreateSnapshot(), NodePlace.Effect, []).Any(), "Deleting the node must clear the problem.");
        _ = root;
    }

    // #316: a CPU particle stage reads its owner's phase; it cannot enter one, also from a Graph Group in the stage.
    private static void VerifyPhasesInStages()
    {
        var (graph, ids) = PhaseFixtures.Create();
        NodeAvailability.RequireUsable(graph);
        foreach (var kind in new[] { "EnterStart", "EnterLoop", "EnterEnd" })
            foreach (var stage in new[] { "CpuParticleSpawn", "CpuParticleUpdate" })
                foreach (var grouped in new[] { false, true })
                {
                    var enter = FinishFixtures.Node(kind);
                    var path = new List<Guid> { ids[0] };
                    GraphNodeSnapshot Put(GraphNodeSnapshot node)
                    {
                        if (CpuParticleSchema.Name(node.Kind) != stage) return node;
                        path.Add(node.Id);
                        var added = grouped ? FinishFixtures.Node("GraphGroup") with { ChildGraph = new GraphSnapshot([enter], []) } : enter;
                        if (grouped) path.Add(added.Id);
                        return node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, added] } };
                    }
                    var document = graph with { Nodes = graph.Nodes.Select(node => node.Id != ids[0] ? node :
                        node with { ChildGraph = node.ChildGraph! with { Nodes = node.ChildGraph.Nodes.Select(Put).ToArray() } }).ToArray() };
                    RequireNodeError(() => SpawnableGroupPackage.Compile(document), enter.Id, path);
                }
    }

    private static void RequireNodeError(Action compile, Guid nodeId, IReadOnlyList<Guid>? path)
    {
        try
        {
            compile();
        }
        catch (InvalidDataException error)
        {
            Require(NodeAvailability.TryGetNode(error, out var id, out var owners) && id == nodeId &&
                    (path is null || owners.SequenceEqual(path)),
                $"The compile error must point at the node: {error.Message}");
            return;
        }
        throw new InvalidOperationException("Compiling a graph with an unusable node must fail.");
    }

    private static void VerifyWireTypes(World world)
    {
        Require(!NodeAvailability.Carries(NodePlace.CpuRender, "Signal") && NodeAvailability.Carries(NodePlace.Effect, "Signal") &&
                !NodeAvailability.Carries(NodePlace.GpuRender, "Location") && NodeAvailability.Carries(NodePlace.GpuRender, "FloatX3") &&
                NodeAvailability.Carries(NodePlace.CpuRender, "Int32"),
            "Carries disagrees with the type rule.");
        var graph = world.Workspace;
        graph.EnterScopeGraph(world.Places[NodePlace.CpuRender]);
        var signal = GraphNodeDefinition.Find(new GraphNodeKind("Delay"))!;
        graph.PasteSnapshot(new GraphSnapshot([Snapshot(signal)], []), 600, 600);
        var start = graph.Nodes.Single(item => item.Definition.Kind == signal.Kind);
        {
            var reroute = graph.CreateNode(new GraphNodeKind("Reroute"), 700, 600);
            var output = start.Definition.OutputPorts?.FirstOrDefault()?.Id;
            Require(!graph.CanConnectNodes(start, reroute, out var error, sourcePortId: output) && error is not null,
                "A Reroute in a Render Graph must refuse a Signal wire.");
            graph.DeleteNode(reroute);
            graph.DeleteNode(start);
        }
        graph.EnterScopeGraph([]);
    }

    private static void VerifyMcp(World world)
    {
        var graph = world.Workspace;
        graph.EnterScopeGraph(world.Places[NodePlace.GpuRender]);
        var provider = new ActiveGraphProvider(graph);
        string Call(Task<string> task)
        {
            Dispatcher.UIThread.RunJobs();
            return task.GetAwaiter().GetResult();
        }
        var rows = new List<JsonElement>();
        for (var offset = 0; ; offset += 100)
        {
            using var page = JsonDocument.Parse(Call(LiberaFxMcpTools.ListNodeTypes(provider, offset: offset, limit: 100)));
            rows.AddRange(page.RootElement.EnumerateArray().Select(row => row.Clone()));
            if (page.RootElement.GetArrayLength() < 100) break;
        }
        Require(rows.Count > 50 && rows.All(row => row.GetProperty("usableHere").GetBoolean() &&
                    row.GetProperty("places").EnumerateArray().Any(place => place.GetString() == "gpuRender")),
            "MCP must list only the types usable in the active GPU Render Graph.");
        Require(rows.Any(row => row.GetProperty("kind").GetString() == "Sin") &&
                rows.All(row => row.GetProperty("kind").GetString() != "DebugText"), "MCP GPU list is wrong.");
        using (var all = JsonDocument.Parse(Call(LiberaFxMcpTools.ListNodeTypes(provider, kinds: ["DebugText"]))))
        {
            Require(all.RootElement.GetArrayLength() == 1 && !all.RootElement[0].GetProperty("usableHere").GetBoolean(),
                "MCP must still describe a named type and say it is not usable here.");
        }
        var refused = false;
        try { Call(LiberaFxMcpTools.CreateNode(provider, "DebugText")); }
        catch (Exception error) when (error is ModelContextProtocol.McpException or InvalidOperationException) { refused = true; }
        Require(refused && graph.Nodes.All(node => node.Definition.Kind.Value != "DebugText"),
            "MCP must refuse to create a node that is not usable in the active graph.");
        graph.EnterScopeGraph([]);
    }

    // Every node the GPU Render Graph compiler translates is marked usable there, and vice versa.
    private static void VerifyGpuCompilerAgrees(World world)
    {
        var document = world.Workspace.CreateSnapshot();
        var gpuNode = document.Nodes.Single(item => item.Id == world.Places[NodePlace.GpuRender][0]);
        var renderer = gpuNode.ChildGraph!.Nodes.Single(item => item.Id == world.Places[NodePlace.GpuRender][1]);
        var state = GpuParticleEditorService.ReadState(gpuNode);
        var mismatches = new List<string>();
        foreach (var definition in GraphNodeDefinition.AuthoringCore)
        {
            if (Plumbing.Contains(definition.Kind.Value) || definition.Group == "Group boundary" ||
                definition.Kind.Value == RenderGraphSchema.OutputKind || CpuParticleSchema.HasChild(definition.Kind) ||
                GpuRenderGraph.IsRenderer(definition.Kind) || RenderGraphSchema.IsRenderer(definition.Kind)) continue;
            var node = Snapshot(definition);
            if (definition.Kind.Value == "FloatFCurve") node = node with { Curve = new([new(Guid.NewGuid(), 0, 0, 1, 1, CurveInterpolation.Linear), new(Guid.NewGuid(), 1, 1, 1, 1, CurveInterpolation.Linear)]) };
            var test = renderer with { ChildGraph = renderer.ChildGraph! with { Nodes = [.. renderer.ChildGraph.Nodes, node] } };
            if (GraphEnumBranchSchema.TryGetSelector(definition.Kind, out var enumeration, out _, out _)) // #360: it needs its Enum, as on the CPU
            {
                var value = Snapshot(GraphNodeDefinition.Find(new(GraphEnumBranchSchema.ValueKind(enumeration)))!);
                test = renderer with { ChildGraph = renderer.ChildGraph! with
                {
                    Nodes = [.. renderer.ChildGraph.Nodes, value, node], Connections = [.. renderer.ChildGraph.Connections, new(value.Id, node.Id, "selector", null)]
                } };
            }
            bool compiles;
            try
            {
                GpuRenderGraph.Compile(test, state, requireUsable: false);
                compiles = true;
            }
            catch (Exception error) when (error is InvalidDataException or InvalidOperationException or NotSupportedException or
                                          KeyNotFoundException or ArgumentException)
            {
                compiles = false;
            }
            // Owner Matrix lowers to a matrix input the kernel builder accepts, but the Render Graph runtimes do not
            // feed the owner transform; it stays unusable in Render Graphs as before #121.
            if (definition.Kind.Value == "OwnerMatrix") compiles = false;
            // #128: Ribbon Facing belongs to ribbon graphs (a sprite graph rejects it, as on CPU); a GPU particle
            // ribbon compiles it (GpuRenderGraph.CompileRibbon, checked in --render-graph).
            if (definition.Kind.Value == RenderGraphOrientationLowering.RibbonFacingKind)
                compiles = GpuRenderGraph.CompileRibbon(RenderGraphOrientationTests.RibbonFacing(0)).Stride == LiberaFx.Converter.Gpu.GpuRenderKernel.RibbonStride;
            if (compiles != definition.Places.IsUsable(NodePlace.GpuRender))
                mismatches.Add($"{definition.TypeName} (compiles {compiles}, marked {definition.Places.Use(NodePlace.GpuRender)})");
        }
        Require(mismatches.Count == 0, "GPU Render Graph compiler and node places disagree: " + string.Join(", ", mismatches));
    }

    // docs/site/render-graph.md (+ ja) list the GPU Render Graph nodes from the definitions (Tools/Write-NodeAvailability.py).
    private static void VerifyDocs()
    {
        var english = Path.Combine("Editor", "Assets", "Translations");
        var names = Directory.EnumerateFiles(english, "*.en.json")
            .SelectMany(path => JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(path))!)
            .GroupBy(pair => pair.Key).ToDictionary(group => group.Key, group => group.Last().Value);
        var expected = GraphNodeDefinition.Core
            .Where(definition => definition.Places.IsUsable(NodePlace.GpuRender) && !Plumbing.Contains(definition.Kind.Value) &&
                                 definition.Group != "Group boundary" && !definition.IsInternalRuntime)
            .Select(definition => names.GetValueOrDefault(definition.DisplayNameKey ?? "", definition.Name))
            .ToHashSet(StringComparer.Ordinal);
        var page = File.ReadAllText(Path.Combine("docs", "site", "render-graph.md"));
        var block = Regex.Match(page, "<!-- node-availability:gpuRender:begin -->\\r?\\n(.*?)\\r?\\n<!-- node-availability:gpuRender:end -->",
            RegexOptions.Singleline);
        Require(block.Success, "render-graph.md lost its generated GPU node list.");
        var listed = block.Groups[1].Value.Split(", ").ToHashSet(StringComparer.Ordinal);
        Require(listed.SetEquals(expected),
            "render-graph.md's GPU node list is out of date (python Tools/Write-NodeAvailability.py). Missing: " +
            string.Join(", ", expected.Except(listed)) + "; extra: " + string.Join(", ", listed.Except(expected)));
    }

    private static void VerifySamples()
    {
        var count = 0;
        foreach (var file in Directory.EnumerateFiles(Path.Combine("Editor", "Assets", "Samples"), "*.lfxproj"))
        {
            using var stream = File.OpenRead(file);
            var loaded = Task.Run(() => ProjectDocumentReader.LoadAsync(stream)).GetAwaiter().GetResult();
            var problems = NodeAvailability.Problems(loaded.Graph, NodePlace.Effect, []).ToArray();
            Require(problems.Length == 0, $"{Path.GetFileName(file)}: " + string.Join("; ", problems.Select(NodeAvailability.Describe)));
            count++;
        }
        Require(count > 10, "The samples were not found (run from the repository root).");
    }

    private static GraphNodeSnapshot Snapshot(GraphNodeDefinition definition) =>
        new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    // A document with one graph of every place, entered through the editor's own navigation.
    internal sealed record World(GraphWorkspaceViewModel Workspace, Dictionary<NodePlace, Guid[]> Places)
    {
        public static World Create()
        {
            var builder = new GraphWorkspaceViewModel(new UndoRedoManager());
            var spawnable = builder.CreateNode(GraphNodeKind.SpawnableGroup, 0, 200);
            var cpu = builder.CreateNode(new GraphNodeKind("CpuParticle"), 0, 400);
            var gpu = GpuParticleEditorService.Create(builder, 0, 600);
            var texture = builder.CreateNode(new GraphNodeKind("ProceduralTexture"), 0, 800);
            var material = builder.CreateNode(new GraphNodeKind("ProceduralMaterial"), 0, 1000);
            var root = builder.CreateSnapshot();
            root = GraphLayers.Ensure(root, GraphLayer.Field, out var field);
            root = GraphLayers.Ensure(root, GraphLayer.Topology, out var topology);
            root = GraphLayers.Ensure(root, GraphLayer.Attribute, out var attribute);
            root = GraphLayers.EnsureLocalField(root, out var localField);
            var withConstraint = ParticleConnect.Add(root.Nodes.Single(node => node.Id == cpu.Id), GraphLayers.ParticleConstraintKind, out var constraint);
            root = root with { Nodes = root.Nodes.Select(node => node.Id == cpu.Id ? withConstraint : node).ToArray() };
            var custom = WithRule(GraphNodeDefinition.Find(TopologyLayer.CustomKind)!);
            var points = WithRule(GraphNodeDefinition.Find(new GraphNodeKind(PointAttributeCompilation.OwnerKind))!);
            root = root with
            {
                Nodes = root.Nodes.Select(node =>
                    node.Id == topology.Id ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, custom] } } :
                    node.Id == attribute.Id ? node with { ChildGraph = node.ChildGraph! with { Nodes = [.. node.ChildGraph.Nodes, points] } } :
                    node).ToArray()
            };
            root = PreviewMotionGraph.With(root, PreviewMotionGraph.CreateDefault());
            var motion = PreviewMotionGraph.Find(root)!;
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(root);
            var cpuNode = root.Nodes.Single(node => node.Id == cpu.Id);
            var gpuNode = root.Nodes.Single(node => node.Id == gpu.Id);
            Guid Child(GraphNodeSnapshot owner, Func<GraphNodeSnapshot, bool> match) => owner.ChildGraph!.Nodes.First(match).Id;
            return new World(workspace, new Dictionary<NodePlace, Guid[]>
            {
                [NodePlace.Effect] = [],
                [NodePlace.Spawnable] = [spawnable.Id],
                [NodePlace.Particle] = [cpu.Id],
                [NodePlace.Emission] = [cpu.Id, Child(cpuNode, node => ParticleEmission.IsStage(node.Kind))],
                [NodePlace.CpuSpawn] = [cpu.Id, Child(cpuNode, node => node.Kind.Value == "CpuParticleSpawn")],
                [NodePlace.CpuUpdate] = [cpu.Id, Child(cpuNode, node => node.Kind.Value == "CpuParticleUpdate")],
                [NodePlace.CpuRender] = [cpu.Id, Child(cpuNode, node => RenderGraphSchema.IsRenderer(node.Kind))],
                [NodePlace.GpuRender] = [gpu.Id, Child(gpuNode, node => GpuRenderGraph.IsRenderer(node.Kind))],
                [NodePlace.CustomTopology] = [topology.Id, custom.Id],
                [NodePlace.PointAttributes] = [attribute.Id, points.Id],
                [NodePlace.Field] = [field.Id],
                [NodePlace.Topology] = [topology.Id],
                [NodePlace.Attribute] = [attribute.Id],
                [NodePlace.LocalField] = [localField.Id],
                [NodePlace.Constraint] = [cpu.Id, ParticleConnect.Stage(cpuNode)!.Id, constraint.Id],
                [NodePlace.ProceduralTexture] = [texture.Id],
                [NodePlace.ProceduralMaterial] = [material.Id],
                [NodePlace.PreviewMotion] = [motion.Id],
            });
        }

        private static GraphNodeSnapshot WithRule(GraphNodeDefinition definition) =>
            new(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                ChildGraph: RenderGraphSchema.CreateDefault(definition.Kind));
    }
}
