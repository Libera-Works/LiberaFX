using System.Globalization;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #504: when particles are placed one per point on a Text Point Set whose point count is larger than the system's Capacity,
// the particle card shows a notice with both numbers (in English and Japanese). No notice when the count is not known or when
// the system does not mean one particle for each point. Follows edits of text, size, spacing and capacity without
// recalculating outlines when a cached count exists.
internal static class TextCapacityHintTests
{
    public static void Run()
    {
        var wrong = new List<string>();
        var samples = CheckBundledSamples();
        if (samples is not null) wrong.Add(samples);

        CheckCpuEditsAndCaching(wrong);
        CheckGpuParticle(wrong);
        CheckGroupsAndEffectNodes(wrong);
        CheckUnknownCountExclusions(wrong);
        CheckNotOnePerPointExclusions(wrong);

        if (wrong.Count != 0) throw new InvalidOperationException(string.Join(Environment.NewLine, wrong));
        Console.WriteLine($"Text capacity hints: passed; {BundledSamples.Names.Count} bundled samples clean.");
    }

    private static string? CheckBundledSamples()
    {
        var unexpected = new List<string>();
        foreach (var name in BundledSamples.Names)
        {
            var found = TextCapacityHints.Of(BundledSamples.Open(name)).ToArray();
            if (found.Length != 0)
                unexpected.Add($"{name}: {string.Join(", ", found.Select(f => $"{f.Particle} ({f.PointCount} > {f.Capacity})"))}");
        }
        return unexpected.Count == 0 ? null : "Bundled sample(s) unexpectedly flagged:\n" + string.Join(Environment.NewLine, unexpected);
    }

    private static void CheckCpuEditsAndCaching(List<string> wrong)
    {
        var baseGraph = WithCpuCapacity(BundledSamples.Open("CpuTextBurst"), 500);
        var attrLayer = GraphLayers.Find(baseGraph, GraphLayer.Attribute)!;
        var textSnapshot = attrLayer.ChildGraph!.Nodes.Single(TextPointSource.IsText);
        var initialCount = TextPointSource.PointCount(textSnapshot);
        if (initialCount is not > 1000)
        {
            wrong.Add($"Expected CpuTextBurst to have > 1000 points, got {initialCount?.ToString() ?? "null"}.");
            return;
        }
        var countText = initialCount.Value.ToString(CultureInfo.InvariantCulture);

        var hints = TextCapacityHints.Of(baseGraph).ToArray();
        if (hints is not [{ Particle: "Letters", PointSet: "Word", PointCount: var hc, Capacity: 500 }] || hc != initialCount.Value)
            wrong.Add($"Direct hint expected (Letters, Word, {countText}, 500), got {hints.Length} item(s).");

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(baseGraph);
        var cpuNode = workspace.Nodes.Single(n => CpuParticleSchema.IsContainer(n.Definition.Kind));

        // Both English and Japanese notices include both numbers and name the particle card.
        var textService = LocalizationService.Shared;
        var savedLanguage = textService.SelectedLanguage;
        try
        {
            textService.SelectedLanguage = textService.Languages.Single(l => l.Id == "en");
            workspace.RefreshTypeDiagnostics();
            var enMsg = ProblemMessage(workspace, cpuNode, "EN initial", wrong);
            if (enMsg is not null && (!enMsg.StartsWith("Letters", StringComparison.Ordinal) ||
                !enMsg.Contains(countText, StringComparison.Ordinal) || !enMsg.Contains("500", StringComparison.Ordinal)))
                wrong.Add($"EN notice missing expected text/numbers: {enMsg}");

            textService.SelectedLanguage = textService.Languages.Single(l => l.Id == "ja");
            workspace.RefreshTypeDiagnostics();
            var jaMsg = ProblemMessage(workspace, cpuNode, "JA initial", wrong);
            if (jaMsg is not null && (!jaMsg.StartsWith("Letters", StringComparison.Ordinal) ||
                !jaMsg.Contains(countText, StringComparison.Ordinal) || !jaMsg.Contains("500", StringComparison.Ordinal) || jaMsg == enMsg))
                wrong.Add($"JA notice missing expected text/numbers or unchanged from EN: {jaMsg}");
        }
        finally
        {
            textService.SelectedLanguage = savedLanguage;
            workspace.RefreshTypeDiagnostics();
        }

        // Editing capacity must follow cleanly and NEVER recalculate Text outlines.
        var builds = TextPointSource.BakedBuilds;
        workspace.SetParameter(cpuNode, "capacity", JsonSerializer.SerializeToElement(750));
        var msg750 = ProblemMessage(workspace, cpuNode, "capacity=750", wrong);
        if (msg750 is not null && (!msg750.Contains(countText, StringComparison.Ordinal) || !msg750.Contains("750", StringComparison.Ordinal)))
            wrong.Add($"Updated capacity 750 missing from notice: {msg750}");
        if (TextPointSource.BakedBuilds != builds)
            wrong.Add($"Capacity edit (500 -> 750) recalculated Text outlines ({builds} -> {TextPointSource.BakedBuilds}).");

        workspace.SetParameter(cpuNode, "capacity", JsonSerializer.SerializeToElement(initialCount.Value));
        if (workspace.TypeProblems.Count != 0 || cpuNode.HasDiagnostics)
            wrong.Add("Setting capacity == pointCount must clear the notice.");
        if (TextPointSource.BakedBuilds != builds)
            wrong.Add($"Capacity edit to exact fit recalculated Text outlines ({builds} -> {TextPointSource.BakedBuilds}).");

        workspace.History.Undo();
        cpuNode = workspace.GetNode(cpuNode.Id);   // undo makes the cards anew
        var undoMsg = ProblemMessage(workspace, cpuNode, "undo capacity", wrong);
        if (undoMsg is not null && !undoMsg.Contains("750", StringComparison.Ordinal))
            wrong.Add($"Undo did not restore capacity=750 notice: {undoMsg}");
        if (TextPointSource.BakedBuilds != builds)
            wrong.Add($"Undo capacity recalculated Text outlines ({builds} -> {TextPointSource.BakedBuilds}).");

        // Raise capacity slightly above initialCount, then edit spacing, size, and text on the Text card.
        var capAbove = initialCount.Value + 50;
        workspace.SetParameter(cpuNode, "capacity", JsonSerializer.SerializeToElement(capAbove));
        if (workspace.TypeProblems.Count != 0) wrong.Add($"Capacity {capAbove} should fit {initialCount.Value} points.");

        // Edit spacing smaller -> more points -> notice returns.
        workspace.NavigateToNode([attrLayer.Id], textSnapshot.Id);
        var textCard = workspace.Nodes.Single(n => n.Id == textSnapshot.Id);
        workspace.SetParameter(textCard, "spacing", JsonSerializer.SerializeToElement(0.02));
        workspace.NavigateToNode([], Guid.Empty);
        var afterSmallSpacing = ProblemMessage(workspace, workspace.Nodes.Single(n => n.Id == cpuNode.Id), "smaller spacing", wrong);
        if (afterSmallSpacing is not null && !afterSmallSpacing.Contains(capAbove.ToString(CultureInfo.InvariantCulture), StringComparison.Ordinal))
            wrong.Add($"Notice after shrinking spacing missing capacity {capAbove}: {afterSmallSpacing}");

        // Subsequent capacity edit on that same spacing must hit the count cache (no outline recalculation).
        var buildsAfterSpacing = TextPointSource.BakedBuilds;
        workspace.SetParameter(workspace.Nodes.Single(n => n.Id == cpuNode.Id), "capacity", JsonSerializer.SerializeToElement(capAbove + 1));
        if (TextPointSource.BakedBuilds != buildsAfterSpacing)
            wrong.Add($"Capacity edit after spacing change recalculated Text outlines ({buildsAfterSpacing} -> {TextPointSource.BakedBuilds}).");

        // Restore spacing larger -> fits again, and hits the cached count without recalculating outlines.
        var buildsBeforeRestore = TextPointSource.BakedBuilds;
        workspace.NavigateToNode([attrLayer.Id], textSnapshot.Id);
        textCard = workspace.Nodes.Single(n => n.Id == textSnapshot.Id);
        workspace.SetParameter(textCard, "spacing", JsonSerializer.SerializeToElement(0.045));
        workspace.NavigateToNode([], Guid.Empty);
        if (workspace.TypeProblems.Count != 0) wrong.Add("Restoring spacing=0.045 should clear the notice.");
        if (TextPointSource.BakedBuilds != buildsBeforeRestore)
            wrong.Add($"Restoring cached spacing recalculated Text outlines ({buildsBeforeRestore} -> {TextPointSource.BakedBuilds}).");

        // Edit size larger (1.5 -> 2.8) -> more points -> notice returns.
        workspace.NavigateToNode([attrLayer.Id], textSnapshot.Id);
        textCard = workspace.Nodes.Single(n => n.Id == textSnapshot.Id);
        workspace.SetParameter(textCard, "size", JsonSerializer.SerializeToElement(2.8));
        workspace.NavigateToNode([], Guid.Empty);
        ProblemMessage(workspace, workspace.Nodes.Single(n => n.Id == cpuNode.Id), "larger size", wrong);

        // Restore size=1.5, then edit text to a much longer word -> more points -> notice returns.
        workspace.NavigateToNode([attrLayer.Id], textSnapshot.Id);
        textCard = workspace.Nodes.Single(n => n.Id == textSnapshot.Id);
        workspace.SetParameter(textCard, "size", JsonSerializer.SerializeToElement(1.5));
        workspace.SetText(textCard, new TextChoice("LIBERA FX LETTERS", "", "", 700));
        workspace.NavigateToNode([], Guid.Empty);
        ProblemMessage(workspace, workspace.Nodes.Single(n => n.Id == cpuNode.Id), "longer text", wrong);
    }

    private static void CheckGpuParticle(List<string> wrong)
    {
        var baseBurst = BundledSamples.Open("CpuTextBurst");
        var attrLayer = GraphLayers.Find(baseBurst, GraphLayer.Attribute)!;
        var textNode = attrLayer.ChildGraph!.Nodes.Single(TextPointSource.IsText);
        var pointCount = TextPointSource.PointCount(textNode)!.Value;

        var baseProgram = GpuSamples.CreateEmitter(500);
        var spawnId = baseProgram.Kernels.First(k => k.Stage == KernelStage.Spawn).Id;
        var spawn = GpuDsl.Compile("""
            let where = pointSetSample("Word:vertex:0", particleId);
            @Position = pointSetRead("Position", where);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 5;
            @Size = float2(0.1, 0.1);
            @Color = float4(1, 1, 1, 1);
            """, spawnId, KernelStage.Spawn);
        var program = baseProgram with { Kernels = [.. baseProgram.Kernels.Select(k => k.Id == spawnId ? spawn : k)] };
        var state = new GpuEditorState { Program = program };
        var emission = OnePerPointEmission("Word");
        var gpuDef = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var gpuNode = new GraphNodeSnapshot(Guid.NewGuid(), gpuDef.Kind, "GpuLetters", 0, 0, gpuDef.PortType, gpuDef.PortCategory,
            ChildGraph: new([emission], []),
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState", JsonSerializer.SerializeToElement(state, GpuParticleEditorService.Json))]);
        var graph = new GraphSnapshot([gpuNode, attrLayer], []);

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(graph);
        var vm = workspace.Nodes.Single(n => n.Id == gpuNode.Id);
        var msg = ProblemMessage(workspace, vm, "GPU low capacity", wrong);
        if (msg is not null && (!msg.Contains(pointCount.ToString(CultureInfo.InvariantCulture), StringComparison.Ordinal) ||
            !msg.Contains("500", StringComparison.Ordinal)))
            wrong.Add($"GPU notice missing numbers: {msg}");

        // Raising GPU capacity clears the notice with zero outline recalculation.
        var builds = TextPointSource.BakedBuilds;
        var raisedState = state with { Program = state.Program with { Capacity = (uint)pointCount } };
        workspace.SetParameter(vm, GpuParticleEditorService.ParameterId,
            JsonSerializer.SerializeToElement(raisedState, GpuParticleEditorService.Json));
        if (workspace.TypeProblems.Count != 0 || vm.HasDiagnostics)
            wrong.Add("Raising GPU capacity to pointCount must clear the notice.");
        if (TextPointSource.BakedBuilds != builds)
            wrong.Add($"GPU capacity edit recalculated Text outlines ({builds} -> {TextPointSource.BakedBuilds}).");

        // GPU particle with static EmissionBurst >= pointCount and Capacity < pointCount also warns.
        var burstGpu = gpuNode with { ChildGraph = new([ParticleEmission.Create(Guid.NewGuid(), 0, pointCount)], []) };
        if (TextCapacityHints.Of(new([burstGpu, attrLayer], [])).Count() != 1)
            wrong.Add("GPU particle with static EmissionBurst >= pointCount and Capacity < pointCount must report a notice.");
    }

    private static void CheckGroupsAndEffectNodes(List<string> wrong)
    {
        var baseGraph = WithCpuCapacity(BundledSamples.Open("CpuTextBurst"), 500);
        var cpu = baseGraph.Nodes.Single(n => CpuParticleSchema.IsContainer(n.Kind));
        var attrLayer = GraphLayers.Find(baseGraph, GraphLayer.Attribute)!;

        foreach (var kind in new[] { GraphNodeKind.GraphGroup, GraphNodeKind.SpawnableGroup })
        {
            var def = GraphNodeDefinition.Find(kind)!;
            var group = new GraphNodeSnapshot(Guid.NewGuid(), def.Kind, kind.Value, 0, 0, def.PortType, def.PortCategory, ChildGraph: new([cpu], []));
            var wrapped = new GraphSnapshot([group, attrLayer], []);
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(wrapped);
            var shown = workspace.Nodes.Single(n => n.Id == group.Id);
            // A Spawnable Group with one burst and no Life Time is left empty: it has that note too, and neither takes the other's place.
            var emptyNote = LocalizationService.Shared.Get(IdleEndHints.LeftEmptyKey, group.Name);
            var others = workspace.TypeProblems.Where(problem => problem.Message != emptyNote).ToArray();
            if (workspace.TypeProblems.Count - others.Length != (kind == GraphNodeKind.SpawnableGroup ? 1 : 0))
                wrong.Add($"Grouped notice ({kind.Value}): the note of a group that is left empty is there {workspace.TypeProblems.Count - others.Length} times.");
            if (others is not [var notice] || notice.Node.Id != group.Id || !shown.HasDiagnostics || !shown.DiagnosticToolTip!.Contains(notice.Message, StringComparison.Ordinal))
            {
                wrong.Add($"Grouped notice ({kind.Value}) missing on parent card.");
                continue;
            }
            notice.SelectCommand.Execute(null);
            if (workspace.SelectedNode?.Id != cpu.Id)
                wrong.Add($"Selecting grouped notice ({kind.Value}) did not navigate to {cpu.Name}.");
        }

        // Effect node copy inside SpawnableGroup is its own effect file; outer root must not report it.
        var effectDef = GraphNodeDefinition.Find(GraphNodeKind.SpawnableGroup)!;
        var effectNode = EffectNodeSchema.WithLink(new GraphNodeSnapshot(Guid.NewGuid(), effectDef.Kind, "PlacedEffect", 0, 0,
            effectDef.PortType, effectDef.PortCategory, ChildGraph: new([cpu], [])), new("Placed.lfxproj", Guid.NewGuid()));
        if (TextCapacityHints.Of(new([effectNode, attrLayer], [])).Any())
            wrong.Add("Placed Effect node should not produce outer Text capacity notices.");
    }

    private static void CheckUnknownCountExclusions(List<string> wrong)
    {
        var baseGraph = WithCpuCapacity(BundledSamples.Open("CpuTextBurst"), 100);
        var cpu = baseGraph.Nodes.Single(n => CpuParticleSchema.IsContainer(n.Kind));
        var attrLayer = GraphLayers.Find(baseGraph, GraphLayer.Attribute)!;
        var textNode = attrLayer.ChildGraph!.Nodes.Single(TextPointSource.IsText);
        var outputNode = attrLayer.ChildGraph.Nodes.Single(n => n.Kind.Value == PointSetTable.OutputKind);

        GraphSnapshot WithAttributeGraph(GraphSnapshot attrGraph) =>
            new([cpu, attrLayer with { ChildGraph = attrGraph }], []);

        // 1. Text with points = "curves"
        var curvesText = WithParam(textNode, "points", "string", "curves");
        AssertNone("Text in curves mode", WithAttributeGraph(attrLayer.ChildGraph with { Nodes = [curvesText, outputNode] }), wrong);

        // 2. Text with empty text (broken/unknown count)
        var emptyText = WithParam(textNode, "text", "string", "");
        AssertNone("Empty text", WithAttributeGraph(attrLayer.ChildGraph with { Nodes = [emptyText, outputNode] }), wrong);

        // 3. External Points from the game (slot, bones, shared)
        var extDef = GraphNodeDefinition.Find(new(PointSetTable.ExternalPointsKind))!;
        foreach (var source in new[] { "slot", "bones", "shared" })
        {
            var ext = new GraphNodeSnapshot(Guid.NewGuid(), extDef.Kind, "FromGame", 0, 0, extDef.PortType, extDef.PortCategory,
                Parameters: [new("source", "string", JsonSerializer.SerializeToElement(source)), new("slot", "string", JsonSerializer.SerializeToElement("Word"))]);
            var outNode = new GraphNodeSnapshot(outputNode.Id, outputNode.Kind, outputNode.Name, outputNode.X, outputNode.Y,
                outputNode.PortType, outputNode.PortCategory, Parameters: outputNode.Parameters);
            AssertNone($"ExternalPoints ({source})",
                WithAttributeGraph(new([ext, outNode], [new(ext.Id, outNode.Id, "model", "points")])), wrong);
        }

        // 4. Point Set library wrapping Text: soft (game swaps it -> no notice), hard (baked -> notice)
        var libraryAsset = PointSetLibrary.New("Words", attrLayer.ChildGraph);
        var libBase = new GraphNodeSnapshot(Guid.NewGuid(), extDef.Kind, "Lib", 0, 0, extDef.PortType, extDef.PortCategory, Parameters: []);
        var softLib = PointSetLibrary.WithLink(libBase, libraryAsset, "Word", soft: true);
        AssertNone("Soft Point Set library",
            WithAttributeGraph(new([softLib, outputNode], [new(softLib.Id, outputNode.Id, "model", "points")])), wrong);

        var hardLib = PointSetLibrary.WithLink(libBase, libraryAsset, "Word", soft: false);
        if (TextCapacityHints.Of(WithAttributeGraph(new([hardLib, outputNode], [new(hardLib.Id, outputNode.Id, "model", "points")]))).Count() != 1)
            wrong.Add("Hard Point Set library wrapping Text should warn when capacity < pointCount.");

        // 5. PointSetWeight or MergeDistance > 0 or UseFrozen
        var weightDef = GraphNodeDefinition.Find(new(PointSetTable.WeightKind))!;
        var weight = new GraphNodeSnapshot(Guid.NewGuid(), weightDef.Kind, "Weight", 0, 0, weightDef.PortType, weightDef.PortCategory);
        AssertNone("PointSetWeight filters points", WithAttributeGraph(new([textNode, weight, outputNode],
            [new(textNode.Id, weight.Id, "value", "points"), new(weight.Id, outputNode.Id, "model", "points")])), wrong);

        var mergedOut = WithParam(outputNode, "mergeDistance", "float", 0.05);
        AssertNone("MergeDistance > 0", WithAttributeGraph(attrLayer.ChildGraph with { Nodes = [textNode, mergedOut] }), wrong);
    }

    private static void CheckNotOnePerPointExclusions(List<string> wrong)
    {
        var baseGraph = WithCpuCapacity(BundledSamples.Open("CpuTextBurst"), 100);
        var cpu = baseGraph.Nodes.Single(n => CpuParticleSchema.IsContainer(n.Kind));
        var attrLayer = GraphLayers.Find(baseGraph, GraphLayer.Attribute)!;

        // Helper to replace stage inside cpu
        GraphSnapshot WithStages(GraphSnapshot? emission = null, Func<GraphNodeSnapshot, GraphNodeSnapshot>? mapStage = null)
        {
            var nextCpu = cpu with
            {
                ChildGraph = cpu.ChildGraph! with
                {
                    Nodes = [.. cpu.ChildGraph.Nodes.Select(stage =>
                    {
                        if (emission is not null && ParticleEmission.IsStage(stage.Kind)) return stage with { ChildGraph = emission };
                        if (mapStage is not null) return mapStage(stage);
                        return stage;
                    })]
                }
            };
            return new([nextCpu, attrLayer], []);
        }

        // 1. Random PointSetSample (index unwired = -1) with continuous Rate emission
        var rateOnlyEmission = ParticleEmission.Create(Guid.NewGuid(), 50, 0).ChildGraph!;
        AssertNone("CPU random PointSetSample + Rate",
            WithStages(rateOnlyEmission, stage =>
            {
                if (CpuParticleSchema.Name(stage.Kind) != "CpuParticleUpdate") return stage;
                var cg = stage.ChildGraph!;
                var sampleIds = cg.Nodes.Where(n => n.Kind.Value == "PointSetSample").Select(n => n.Id).ToHashSet();
                return stage with
                {
                    ChildGraph = cg with { Connections = [.. cg.Connections.Where(e => !(sampleIds.Contains(e.TargetNodeId) && e.TargetPortId == "index"))] }
                };
            }), wrong);

        // 2. Indexed PointSetSample + continuous Rate-only emission (no PointSetCount, Burst = 0)
        AssertNone("CPU indexed PointSetSample + Rate-only emission", WithStages(rateOnlyEmission), wrong);

        // 3. Indexed PointSetSample + small fixed Burst (50 <= Capacity 100)
        AssertNone("CPU indexed PointSetSample + small fixed Burst",
            WithStages(ParticleEmission.Create(Guid.NewGuid(), 0, 50).ChildGraph!), wrong);

        // 4. Surface sampling (even with Burst = PointSetCount)
        AssertNone("CPU surface PointSetSample",
            WithStages(null, stage =>
            {
                if (CpuParticleSchema.Name(stage.Kind) != "CpuParticleUpdate") return stage;
                var cg = stage.ChildGraph!;
                return stage with
                {
                    ChildGraph = cg with
                    {
                        Nodes = [.. cg.Nodes.Select(n => n.Kind.Value == "PointSetSample" ? WithParam(n, "domain", "string", "surface") : n)]
                    }
                };
            }), wrong);

        // 5. PointSetCount with domain="surface" (triangles) in Emission
        AssertNone("Emission PointSetCount(surface)",
            WithStages(WithEmissionCountDomain("surface")), wrong);

        // 6. PointSetSample with indexMode="fit"
        AssertNone("PointSetSample indexMode=fit",
            WithStages(null, stage =>
            {
                if (CpuParticleSchema.Name(stage.Kind) != "CpuParticleUpdate") return stage;
                var cg = stage.ChildGraph!;
                return stage with
                {
                    ChildGraph = cg with
                    {
                        Nodes = [.. cg.Nodes.Select(n => n.Kind.Value == "PointSetSample" ? WithParam(n, "indexMode", "string", "fit") : n)]
                    }
                };
            }), wrong);

        // 7. EmitFromShape picking random points of Word (even with large Burst and no PointSetSample)
        var emitDef = GraphNodeDefinition.Find(new(EmitShapes.NodeKind))!;
        var emitShape = new GraphNodeSnapshot(Guid.NewGuid(), emitDef.Kind, "FromText", 0, 0, emitDef.PortType, emitDef.PortCategory,
            Parameters: [new("shape", "string", JsonSerializer.SerializeToElement("Word")), new("pick", "string", JsonSerializer.SerializeToElement("points"))]);
        AssertNone("CPU EmitFromShape(points)",
            WithStages(ParticleEmission.Create(Guid.NewGuid(), 0, 5000).ChildGraph!, stage =>
            {
                if (CpuParticleSchema.Name(stage.Kind) == "CpuParticleUpdate")
                    return stage with
                    {
                        ChildGraph = stage.ChildGraph! with { Nodes = [.. stage.ChildGraph.Nodes.Where(n => n.Kind.Value != "PointSetSample")] }
                    };
                if (CpuParticleSchema.Name(stage.Kind) != "CpuParticleSpawn") return stage;
                var cg = stage.ChildGraph!;
                var outNode = cg.Nodes.First(n => n.Kind.Value == "CpuParticleAttributesOutput");
                return stage with
                {
                    ChildGraph = new([.. cg.Nodes, emitShape], [.. cg.Connections, new(emitShape.Id, outNode.Id, "position", "position")])
                };
            }), wrong);

        // 8. GPU random PointSetSample (constant -1)
        var gpuDef = GraphNodeDefinition.Find(GpuParticleEditorService.Kind)!;
        var baseGpu = GpuSamples.CreateEmitter(100);
        var gpuSpawnId = baseGpu.Kernels.First(k => k.Stage == KernelStage.Spawn).Id;
        var randomGpu = GpuDsl.Compile("""
            let where = pointSetSample("Word:vertex:0", -1);
            @Position = pointSetRead("Position", where);
            @Velocity = float3(0, 0, 0);
            @Lifetime = 5;
            @Size = float2(0.1, 0.1);
            @Color = float4(1, 1, 1, 1);
            """, gpuSpawnId, KernelStage.Spawn);
        var gpuNode = new GraphNodeSnapshot(Guid.NewGuid(), gpuDef.Kind, "GpuSparks", 0, 0, gpuDef.PortType, gpuDef.PortCategory,
            ChildGraph: new([ParticleEmission.Create(Guid.NewGuid(), 20, 0)], []),
            Parameters: [new(GpuParticleEditorService.ParameterId, "gpuState",
                JsonSerializer.SerializeToElement(new GpuEditorState { Program = baseGpu with { Kernels = [.. baseGpu.Kernels.Select(k => k.Id == gpuSpawnId ? randomGpu : k)] } }, GpuParticleEditorService.Json))]);
        AssertNone("GPU random PointSetSample + Rate", new([gpuNode, attrLayer], []), wrong);

        GraphSnapshot WithEmissionCountDomain(string domain)
        {
            var emissionStage = cpu.ChildGraph!.Nodes.Single(s => ParticleEmission.IsStage(s.Kind)).ChildGraph!;
            return emissionStage with
            {
                Nodes = [.. emissionStage.Nodes.Select(n => n.Kind.Value == PointSetCountBinding.Kind ? WithParam(n, "domain", "string", domain) : n)]
            };
        }
    }

    private static string? ProblemMessage(GraphWorkspaceViewModel workspace, GraphNodeViewModel card, string label, List<string> wrong)
    {
        var problems = workspace.TypeProblems.Where(p => p.Node.Id == card.Id).ToArray();
        if (problems.Length != 1 || !card.HasDiagnostics)
        {
            wrong.Add($"{label}: expected 1 diagnostic on {card.Name}, got {problems.Length} (HasDiagnostics={card.HasDiagnostics}).");
            return null;
        }
        return problems[0].Message;
    }

    private static void AssertNone(string label, GraphSnapshot graph, List<string> wrong)
    {
        var found = TextCapacityHints.Of(graph).ToArray();
        if (found.Length != 0) wrong.Add($"{label}: expected no notice, got {found.Length}.");
    }

    private static GraphSnapshot WithCpuCapacity(GraphSnapshot root, int capacity) => root with
    {
        Nodes = [.. root.Nodes.Select(n => CpuParticleSchema.IsContainer(n.Kind) ? WithParam(n, "capacity", "int", capacity) : n)]
    };

    private static GraphNodeSnapshot WithParam<T>(GraphNodeSnapshot node, string id, string type, T value) => node with
    {
        Parameters = [.. (node.Parameters ?? []).Where(p => p.Id != id), new(id, type, JsonSerializer.SerializeToElement(value))]
    };

    private static GraphNodeSnapshot OnePerPointEmission(string set)
    {
        var stage = ParticleEmission.Create(Guid.NewGuid(), 0, 0);
        var graph = stage.ChildGraph!;
        var initial = graph.Nodes.Single(node => node.Name == "Initial Burst");
        var def = GraphNodeDefinition.Find(new(PointSetCountBinding.Kind))!;
        var count = new GraphNodeSnapshot(Guid.NewGuid(), def.Kind, "One for each point", initial.X - 480, initial.Y + 200,
            def.PortType, def.PortCategory, Parameters:
            [new("pointSet", "string", JsonSerializer.SerializeToElement(set)), new("domain", "string", JsonSerializer.SerializeToElement("vertex"))]);
        return stage with
        {
            ChildGraph = graph with { Nodes = [.. graph.Nodes, count], Connections = [.. graph.Connections, new(count.Id, initial.Id, "value", "value")] }
        };
    }
}
