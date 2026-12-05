using System.Text.Json;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Compilation;
using LiberaFx.Services.Mcp;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;

namespace LiberaFx.Tests;

internal static class ParticleTopologyGraphTests
{
    public static void Run()
    {
        VerifyDagValidationAndScheduling();
        VerifyLegacyLift();
        VerifyMultipleSpriteDrawsAndMultiTopologyCollect();
        VerifyWorkspaceDagEditingAndUndo();
        VerifyMcpDagAndDagWindow();
        Console.WriteLine("ParticleTopologyGraphTests passed.");
    }

    private static void VerifyMcpDagAndDagWindow()
    {
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        var cpuKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind;
        var cpu = workspace.CreateNode(cpuKind, 100, 100);
        var rendererId = cpu.ChildGraph!.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind)).Id;
        var provider = new ActiveGraphProvider(workspace);

        static T RunMcp<T>(Task<T> task)
        {
            while (!task.IsCompleted)
            {
                Avalonia.Threading.Dispatcher.UIThread.RunJobs();
                Thread.Sleep(5);
            }
            return task.GetAwaiter().GetResult();
        }

        var chainJson = RunMcp(LiberaFxMcpTools.AddTopologyNode(provider, cpu.Id.ToString("D"), "Chain", "C1"));
        var spatialJson = RunMcp(LiberaFxMcpTools.AddTopologyNode(provider, cpu.Id.ToString("D"), "Spatial", "S1"));
        var chainId = JsonDocument.Parse(chainJson).RootElement.GetProperty("created").GetProperty("topologyId").GetGuid();
        var spatialId = JsonDocument.Parse(spatialJson).RootElement.GetProperty("created").GetProperty("topologyId").GetGuid();

        var mergeJson = RunMcp(LiberaFxMcpTools.AddTopologyNode(provider, cpu.Id.ToString("D"), "Merge", "M1",
            [chainId.ToString("D"), spatialId.ToString("D")]));
        var mergeId = JsonDocument.Parse(mergeJson).RootElement.GetProperty("created").GetProperty("topologyId").GetGuid();

        // Bind renderer from root scope without entering CPU Particle
        var bindJson = RunMcp(LiberaFxMcpTools.BindRendererTopology(provider, rendererId.ToString("D"), mergeId.ToString("D")));
        Require(JsonDocument.Parse(bindJson).RootElement.GetProperty("topologyId").GetGuid() == mergeId,
            "MCP BindRendererTopology from root scope must bind renderer to Merge node.");

        var dagView = new TopologyDagWorkspaceView();
        dagView.Open(workspace, cpu.Id);
        var inspectorView = new TopologyDagNodeInspectorView(workspace, cpu.Id, mergeId);
        workspace.SelectedTopologyNode = (cpu.Id, mergeId);
        Require(workspace.SelectedTopologyNode == (cpu.Id, mergeId), "SelectedTopologyNode must track active selection.");
        dagView.CloseWorkspace();
        Require(workspace.SelectedTopologyNode is null, "Closing TopologyDagWorkspaceView must clear SelectedTopologyNode.");
    }

    private static void VerifyWorkspaceDagEditingAndUndo()
    {
        var history = new UndoRedoManager();
        var workspace = new GraphWorkspaceViewModel(history);
        var cpuKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind;
        var cpu = workspace.CreateNode(cpuKind, 100, 100);

        var chain = workspace.AddTopologyGraphNode(cpu, ParticleTopologyGraphNodeKind.Chain, "RootChain");
        var spatial = workspace.AddTopologyGraphNode(cpu, ParticleTopologyGraphNodeKind.Spatial, "RootSpatial");
        var merge = workspace.AddTopologyGraphNode(cpu, ParticleTopologyGraphNodeKind.Merge, "MergeBoth", [chain.TopologyId]);
        workspace.ConnectTopologyGraphNodes(cpu, spatial.TopologyId, merge.TopologyId);
        workspace.RenameTopologyGraphNode(cpu, merge.TopologyId, "Combined");

        var dag = ParticleTopologyGraph.ReadEffective(cpu.Parameters);
        Require(dag is { Nodes.Count: 3 } &&
                dag.Nodes[2].Name == "Combined" &&
                dag.Nodes[2].ParentTopologyIds.Count == 2,
            "Workspace DAG editing must add, connect, and rename nodes.");

        workspace.DisconnectTopologyGraphNodes(cpu, spatial.TopologyId, merge.TopologyId);
        dag = ParticleTopologyGraph.ReadEffective(cpu.Parameters);
        Require(dag!.Nodes[2].ParentTopologyIds.Count == 1, "DisconnectTopologyGraphNodes must remove parent edge.");

        Require(history.Undo(), "Undo must restore disconnected parent edge.");
        var restoredCpu = workspace.GetNode(cpu.Id);
        dag = ParticleTopologyGraph.ReadEffective(restoredCpu.Parameters);
        Require(dag!.Nodes[2].ParentTopologyIds.Count == 2, "Undo must restore 2 parent edges.");

        workspace.RemoveTopologyGraphNode(restoredCpu, chain.TopologyId);
        dag = ParticleTopologyGraph.ReadEffective(restoredCpu.Parameters);
        Require(dag!.Nodes.Count == 2 && !dag.Nodes[1].ParentTopologyIds.Contains(chain.TopologyId),
            "RemoveTopologyGraphNode must clean up child parent references.");
    }

    private static void VerifyDagValidationAndScheduling()
    {
        var idA = Guid.NewGuid();
        var idB = Guid.NewGuid();
        var idC = Guid.NewGuid();
        var idMerge = Guid.NewGuid();
        var idFilter = Guid.NewGuid();

        // Child listed before parents to verify topological sort
        var graph = new ParticleTopologyGraph(ParticleTopologyGraph.CurrentVersion,
        [
            new(idFilter, ParticleTopologyGraphNodeKind.Filter, [idMerge], 300, 0)
            {
                Name = "Filtered",
                FilterSettings = new ParticleTopologyFilterSettings(1, 50.0)
            },
            new(idMerge, ParticleTopologyGraphNodeKind.Merge, [idA, idB], 200, 0)
            {
                Name = "Merged"
            },
            new(idA, ParticleTopologyGraphNodeKind.Chain, [], 0, 0) { Name = "ChainA" },
            new(idB, ParticleTopologyGraphNodeKind.Spatial, [], 0, 100) { Name = "SpatialB" },
            new(idC, ParticleTopologyGraphNodeKind.ShortestPath, [idFilter], 400, 0) { Name = "PathC" }
        ]);

        var scheduled = ParticleTopologyGraph.Schedule(graph);
        Require(scheduled.Count == 5, "Expected 5 scheduled nodes.");
        var order = scheduled.Select(n => n.TopologyId).ToList();
        Require(order.IndexOf(idA) < order.IndexOf(idMerge) &&
                order.IndexOf(idB) < order.IndexOf(idMerge) &&
                order.IndexOf(idMerge) < order.IndexOf(idFilter) &&
                order.IndexOf(idFilter) < order.IndexOf(idC),
            "Topological schedule must evaluate parents before children.");

        // Round-trip JSON
        var json = ParticleTopologyGraph.Write(graph);
        var parsed = ParticleTopologyGraph.Parse(json);
        Require(parsed.Nodes.Count == 5 && parsed.Nodes[1].ParentTopologyIds.Count == 2,
            "ParticleTopologyGraph JSON round-trip failed.");

        // Cycle rejection
        var cyclic = new ParticleTopologyGraph(ParticleTopologyGraph.CurrentVersion,
        [
            new(idA, ParticleTopologyGraphNodeKind.Filter, [idB]),
            new(idB, ParticleTopologyGraphNodeKind.Filter, [idA])
        ]);
        ExpectInvalid(() => ParticleTopologyGraph.Validate(cyclic), "Cycle must be rejected.");

        // Self-dependency rejection
        var selfDep = new ParticleTopologyGraph(ParticleTopologyGraph.CurrentVersion,
        [
            new(idA, ParticleTopologyGraphNodeKind.Filter, [idA])
        ]);
        ExpectInvalid(() => ParticleTopologyGraph.Validate(selfDep), "Self-dependency must be rejected.");

        // Authoring flexibility: unconnected Filter/Merge and parented Chain/Spatial are valid DAGs
        var flexible = new ParticleTopologyGraph(ParticleTopologyGraph.CurrentVersion,
        [
            new(idA, ParticleTopologyGraphNodeKind.Chain, []),
            new(idB, ParticleTopologyGraphNodeKind.Spatial, [idA]),
            new(idFilter, ParticleTopologyGraphNodeKind.Filter, []),
            new(idMerge, ParticleTopologyGraphNodeKind.Merge, [])
        ]);
        var flexScheduled = ParticleTopologyGraph.Schedule(flexible);
        Require(flexScheduled.Count == 4, "Flexible DAG must schedule all 4 nodes.");
    }

    private static void VerifyLegacyLift()
    {
        var topoId = Guid.NewGuid();
        var legacy = new ParticleTopologySettings(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
            ParticleRibbonMode.Single, 1.0)
        {
            TopologyId = topoId,
            TopologyName = "LegacyChain"
        };
        var parameters = new[]
        {
            new NodeParameterSnapshot(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                JsonSerializer.SerializeToElement(legacy, new JsonSerializerOptions(JsonSerializerDefaults.Web)))
        };
        var lifted = ParticleTopologyGraph.ReadEffective(parameters);
        Require(lifted is { Nodes.Count: 1 } &&
                lifted.Nodes[0].TopologyId == topoId &&
                lifted.Nodes[0].Kind == ParticleTopologyGraphNodeKind.SequentialDiagnostic &&
                lifted.Nodes[0].Name == "LegacyChain",
            "ReadEffective must lift legacy single topology into a 1-node ParticleTopologyGraph.");
    }

    private static void VerifyMultipleSpriteDrawsAndMultiTopologyCollect()
    {
        var cpuKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind;
        var spriteDef = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticleSpriteDraw");
        var spriteKind = spriteDef.Kind;
        var inputMatDef = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticleInputMaterial");
        var matKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "ProceduralMaterial").Kind;
        var texKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "ProceduralTexture").Kind;

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var tex = workspace.CreateNode(texKind, -200, 80);
        var mat = workspace.CreateNode(matKind, 40, 80);
        Require(workspace.TryConnectNodes(tex, mat, out var texErr, "texture0", "value"), $"Texture connect failed: {texErr}");
        var cpu = workspace.CreateNode(cpuKind, 300, 80);
        var matPort = cpu.InputPorts.First(p => p.PortType is "Material" or "ProceduralMaterial").Id;
        Require(workspace.TryConnectNodes(mat, cpu, out var err, matPort, "value"), $"Material connect failed: {err}");

        var topo1 = Guid.NewGuid();
        var topo2 = Guid.NewGuid();
        var child = cpu.ChildGraph!;
        var existingDraw = child.Nodes.Single(n => CpuParticleSchema.IsRenderer(n.Kind));
        var extraInputMat = new GraphNodeSnapshot(Guid.NewGuid(), inputMatDef.Kind, "Material 2", 480, 200,
            inputMatDef.PortType, inputMatDef.PortCategory);
        var extraDraw1 = new GraphNodeSnapshot(Guid.NewGuid(), spriteKind, "SpriteDraw2", 720, 200,
            spriteDef.PortType, spriteDef.PortCategory, Parameters:
            [new NodeParameterSnapshot(ParticleTopology.RendererTopologyParameterId, "string", JsonSerializer.SerializeToElement(topo2.ToString("D")))], ChildGraph: RenderGraphSchema.CreateDefault(spriteKind));
        var extraDraw2 = new GraphNodeSnapshot(Guid.NewGuid(), spriteKind, "UnboundSprite", 720, 320,
            spriteDef.PortType, spriteDef.PortCategory, ChildGraph: RenderGraphSchema.CreateDefault(spriteKind));
        var boundDraw1 = existingDraw with
        {
            Parameters = [new NodeParameterSnapshot(ParticleTopology.RendererTopologyParameterId, "string", JsonSerializer.SerializeToElement(topo1.ToString("D")))]
        };
        var updatedChild = child with
        {
            Nodes = child.Nodes.Where(n => n.Id != existingDraw.Id).Concat([boundDraw1, extraInputMat, extraDraw1, extraDraw2]).ToArray(),
            Connections = child.Connections.Append(new GraphConnectionSnapshot(extraInputMat.Id, extraDraw1.Id, "material", "value")).ToArray()
        };

        var primarySettings = new ParticleTopologySettings(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
            ParticleRibbonMode.Single, 1.0)
        {
            TopologyId = topo1,
            TopologyName = "PrimaryChain"
        };
        var topoGraph = new ParticleTopologyGraph(ParticleTopologyGraph.CurrentVersion,
        [
            new(topo1, ParticleTopologyGraphNodeKind.Chain, [], 0, 0) { Name = "PrimaryChain", Settings = primarySettings },
            new(topo2, ParticleTopologyGraphNodeKind.Spatial, [], 0, 120) { Name = "SpatialNet" }
        ]);
        var rootSnap = workspace.CreateSnapshot();
        var onStartDef = GraphNodeDefinition.Core.Single(d => d.Kind.Value == "OnStart");
        var onStartNode = new GraphNodeSnapshot(Guid.NewGuid(), onStartDef.Kind, "On Start", 0, -120,
            onStartDef.PortType, onStartDef.PortCategory);
        var updatedRoot = rootSnap with
        {
            Nodes = rootSnap.Nodes.Prepend(onStartNode).Select(n => n.Id == cpu.Id
                ? n with
                {
                    ChildGraph = updatedChild,
                    Parameters =
                    [
                        new NodeParameterSnapshot(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                            JsonSerializer.SerializeToElement(primarySettings, new JsonSerializerOptions(JsonSerializerDefaults.Web))),
                        new NodeParameterSnapshot(ParticleTopologyGraph.ParameterId, ParticleTopologyGraph.ParameterType,
                            ParticleTopologyGraph.Write(topoGraph))
                    ]
                }
                : n).ToArray(),
            Connections = rootSnap.Connections.Append(
                new GraphConnectionSnapshot(mat.Id, cpu.Id, CpuParticleSchema.PortId(extraInputMat.Id), "value")).ToArray()
        };

        var selection = CpuRibbonAuthoring.Collect(updatedRoot);
        Require(selection.Entries.Count == 2 &&
                selection.Entries[0].TopologyId == topo1 && selection.Entries[0].RibbonRendererId == boundDraw1.Id &&
                selection.Entries[1].TopologyId == topo2 && selection.Entries[1].RibbonRendererId == extraDraw1.Id,
            "Multi-topology system with 3 SpriteDraws (2 bound + 1 unbound) must collect 2 distinct Ribbon entries.");

        var project = new EngineProjectIdentity("Unreal", Guid.NewGuid());
        var resolver = new ResourceIdentityResolver(
            new ResourceIdentityDocument(1, [], [], [], [], []),
            project,
            new ResourceIdentitySnapshotProbe(new ResourceBindingSnapshot(1, project, true, [], [])));
        var (packageBytes, _) = CpuRibbonPackage.CompileEffectDelivery(selection.Projected, resolver, selection.Entries);
        Require(packageBytes.Length > 0, "Multi-topology CompileEffectDelivery must produce a non-empty LFRD 18 binary.");

        // Unified LFXP v8: Ribbon + ordinary Sprite CPU Particle + OnStart in the same graph
        var extraSpriteCpu = workspace.CreateNode(cpuKind, 300, 320);
        var extraSpriteSnap = workspace.CreateSnapshot().Nodes.Single(n => n.Id == extraSpriteCpu.Id);
        var mixedRoot = updatedRoot with
        {
            Nodes = updatedRoot.Nodes.Append(extraSpriteSnap).ToArray()
        };
        var uvSettings = new ParticleRibbonUvSettings(ParticleRibbonUvMode.ThreeSliceLength, 1.0, 0.3, 0.2, 0.4, 0.8);
        var curveSettings = new ParticleRibbonCurveSettings(true, 6);
        var uvRoot = mixedRoot with
        {
            Nodes = mixedRoot.Nodes.Select(n => n.Id == cpu.Id
                ? n with
                {
                    Parameters = (n.Parameters ?? []).Select(p =>
                        p.Id == ParticleTopology.ParameterId
                            ? new NodeParameterSnapshot(p.Id, p.Type,
                                ParticleTopology.Encode(primarySettings with { UvSettings = uvSettings, CurveSettings = curveSettings }))
                            : p).ToArray()
                }
                : n).ToArray()
        };
        var unifiedPkg = SpawnableGroupPackage.Compile(uvRoot);
        Require(unifiedPkg.RibbonEntries.Count == 2 &&
                unifiedPkg.RibbonEntries[0].UvMode == (byte)ParticleRibbonUvMode.ThreeSliceLength &&
                Math.Abs(unifiedPkg.RibbonEntries[0].UvHeadLength - 0.3) < 1e-6 &&
                Math.Abs(unifiedPkg.RibbonEntries[0].UvHeadEnd - 0.2) < 1e-6 &&
                Math.Abs(unifiedPkg.RibbonEntries[0].UvTailLength - 0.4) < 1e-6 &&
                Math.Abs(unifiedPkg.RibbonEntries[0].UvTailStart - 0.8) < 1e-6 &&
                unifiedPkg.RibbonEntries[0].CurveEnabled &&
                unifiedPkg.RibbonEntries[0].CurveSubdivisions == 6,
            $"Unified SpawnableGroupPackage must preserve RibbonEntries UV/Curve settings, got {unifiedPkg.RibbonEntries.Count} entries.");
        var unifiedBytes = SpawnableGroupPackageBinary.Serialize(unifiedPkg);
        Require(unifiedBytes.Length > 0 && BitConverter.ToUInt16(unifiedBytes, 4) == 9,
            "Unified package must serialize as LFXP format version 9.");
    }

    public static void WriteUeRibbonTransferFixture(string outputPath)
    {
        var cpuKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind;
        var matKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "ProceduralMaterial").Kind;
        var texKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "ProceduralTexture").Kind;

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var tex = workspace.CreateNode(texKind, -200, 80);
        var mat = workspace.CreateNode(matKind, 40, 80);
        Require(workspace.TryConnectNodes(tex, mat, out var texErr, "texture0", "value"), $"Texture connect failed: {texErr}");
        var cpu = workspace.CreateNode(cpuKind, 300, 80);
        var matPort = cpu.InputPorts.First(p => p.PortType is "Material" or "ProceduralMaterial").Id;
        Require(workspace.TryConnectNodes(mat, cpu, out var err, matPort, "value"), $"Material connect failed: {err}");

        var topoId = Guid.NewGuid();
        var primarySettings = new ParticleTopologySettings(ParticleTopology.DiagnosticVersion, ParticleTopologyMode.SequentialDiagnostic,
            ParticleRibbonMode.Single, 1.0)
        {
            TopologyId = topoId,
            TopologyName = "Chain"
        };
        var topoGraph = new ParticleTopologyGraph(ParticleTopologyGraph.CurrentVersion,
        [
            new(topoId, ParticleTopologyGraphNodeKind.Chain, [], 0, 0) { Name = "Chain", Settings = primarySettings }
        ]);
        var rootSnap = workspace.CreateSnapshot();
        var onStartDef = GraphNodeDefinition.Core.Single(d => d.Kind.Value == "OnStart");
        var onStartNode = new GraphNodeSnapshot(Guid.NewGuid(), onStartDef.Kind, "On Start", 0, -120,
            onStartDef.PortType, onStartDef.PortCategory);
        var updatedRoot = rootSnap with
        {
            Nodes = rootSnap.Nodes.Prepend(onStartNode).Select(n => n.Id == cpu.Id
                ? n with
                {
                    Parameters =
                    [
                        new NodeParameterSnapshot(ParticleTopology.ParameterId, ParticleTopology.ParameterType,
                            JsonSerializer.SerializeToElement(primarySettings, new JsonSerializerOptions(JsonSerializerDefaults.Web))),
                        new NodeParameterSnapshot(ParticleTopologyGraph.ParameterId, ParticleTopologyGraph.ParameterType,
                            ParticleTopologyGraph.Write(topoGraph))
                    ]
                }
                : n).ToArray()
        };

        var selection = CpuRibbonAuthoring.Collect(updatedRoot);
        Require(selection.Entries.Count == 1, $"Expected 1 ribbon entry, got {selection.Entries.Count}.");

        var project = new EngineProjectIdentity("Unreal", Guid.NewGuid());
        var resolver = new ResourceIdentityResolver(
            new ResourceIdentityDocument(1, [], [], [], [], []),
            project,
            new ResourceIdentitySnapshotProbe(new ResourceBindingSnapshot(1, project, true, [], [])));
        var (packageBytes, _) = CpuRibbonPackage.CompileEffectDelivery(selection.Projected, resolver, selection.Entries);
        Require(packageBytes.Length > 0, "CompileEffectDelivery must produce a non-empty LFRD 18 binary.");

        var fullPath = Path.GetFullPath(outputPath);
        Directory.CreateDirectory(Path.GetDirectoryName(fullPath)!);
        File.WriteAllBytes(fullPath, packageBytes);
        Console.WriteLine($"Wrote UE ribbon transfer fixture ({packageBytes.Length} bytes) to {fullPath}");
    }

    public static void WriteUeUnifiedRibbonFixture(string outputPath)
    {
        var cpuKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "CpuParticle").Kind;
        var matKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "ProceduralMaterial").Kind;
        var texKind = GraphNodeDefinition.Core.Single(d => d.TypeName == "ProceduralTexture").Kind;
        var onStartKind = GraphNodeDefinition.Core.Single(d => d.Kind.Value == "OnStart").Kind;

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.CreateNode(onStartKind, 0, -120);
        var tex = workspace.CreateNode(texKind, -200, 80);
        var mat = workspace.CreateNode(matKind, 40, 80);
        Require(workspace.TryConnectNodes(tex, mat, out var texErr, "texture0", "value"), $"Texture connect failed: {texErr}");
        var ribbonCpu = workspace.CreateNode(cpuKind, 300, 80);
        var matPort = ribbonCpu.InputPorts.First(p => p.PortType is "Material" or "ProceduralMaterial").Id;
        Require(workspace.TryConnectNodes(mat, ribbonCpu, out var err, matPort, "value"), $"Material connect failed: {err}");
        workspace.AddTopologyGraphNode(ribbonCpu, ParticleTopologyGraphNodeKind.Chain, "Chain");
        // Also place an ordinary Sprite CPU Particle alongside the Ribbon CPU Particle + OnStart
        var spriteCpu = workspace.CreateNode(cpuKind, 300, 320);
        var spriteMatPort = spriteCpu.InputPorts.First(p => p.PortType is "Material" or "ProceduralMaterial").Id;
        Require(workspace.TryConnectNodes(mat, spriteCpu, out var spriteMatErr, spriteMatPort, "value"),
            $"Sprite material connect failed: {spriteMatErr}");

        var package = SpawnableGroupPackage.Compile(workspace.CreateSnapshot());
        Require(package.RibbonEntries.Count == 1, $"Expected 1 unified RibbonEntry, got {package.RibbonEntries.Count}.");
        var bytes = SpawnableGroupPackageBinary.Serialize(package);
        Require(bytes.Length > 0 && BitConverter.ToUInt16(bytes, 4) == 8, "Unified fixture must be LFXP v8.");

        var fullPath = Path.GetFullPath(outputPath);
        Directory.CreateDirectory(Path.GetDirectoryName(fullPath)!);
        File.WriteAllBytes(fullPath, bytes);
        Console.WriteLine($"Wrote UE unified LFXP v8 fixture ({bytes.Length} bytes) to {fullPath}");
    }

    private static void ExpectInvalid(Action action, string message)
    {
        try { action(); }
        catch (InvalidDataException) { return; }
        throw new InvalidOperationException(message);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
