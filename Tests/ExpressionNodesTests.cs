using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Language;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

/// <summary>#621 step 2: expression nodes, owner marks, persistence, mistakes, undo/redo, clipboard, deletion, visibility and compiled package parity.</summary>
internal static class ExpressionNodesTests
{
    public static void Run()
    {
        RunLanguage();
        RunWorkspace();
    }

    public static void RunLanguage()
    {
        ByteForByteWithoutMarks();
        SaveAndLoadWithMarks();
        DamagedMarksAreDroppedWithoutLosingNodes();
        TextToNodesToText();
        MistakesReportColumnAndLeaveGraphUnchanged();
        CompiledPackageMatchesHandBuiltNodes();
        Console.WriteLine("PASS: expression nodes save/load, convert cleanly, drop damaged marks, and compile identically.");
    }

    public static void RunWorkspace()
    {
        WorkspaceSetChangeRemoveUndoRedo();
        WorkspaceCopyCutPasteDelete();
        WorkspaceHidesOnlyMarkedCards();
        WorkspaceRemovesExpressionOnWireEditsAndRestoresOnUndo();
        DroppedMarksFollowSingleRuleAndViewUpdates();
        WorkspaceHistoryTextUsesLocalization();
        ExpressionWiresHiddenAndExternalInputsExposed();
        UiQueriesExcludeExpressionNodes();
        Console.WriteLine("PASS: expression nodes workspace edits, mark rule, history localization, wires, and UI exclusions passed.");
    }

    private static void ByteForByteWithoutMarks()
    {
        var baseText = """
            speed = 2.5
            gain = 1
            scaled = speed * gain
            out = outputProperty(name: 'Speed', value: scaled)
            """;
        var file = new EffectFile();
        file.Graphs.Add(EffectFile.Main, new EffectGraphText
        {
            Code = baseText.Split('\n').Select(line => line.TrimEnd('\r')).ToList()
        });
        var firstRead = EffectReader.Read(EffectFile.Read(file.Write()));
        Require(firstRead.Problems.Count == 0, $"Baseline read failed: {firstRead.Problems.FirstOrDefault()}");
        var baselineBytes = EffectPrinter.Print(firstRead.Graph).Write();
        var secondRead = EffectReader.Read(EffectFile.Read(baselineBytes));
        var roundTripBytes = EffectPrinter.Print(secondRead.Graph).Write();
        Require(baselineBytes.SequenceEqual(roundTripBytes), "A file without marks did not round-trip byte for byte.");
        Require(!baselineBytes.Contains($"\"{EffectReader.ExpressionKey}\"", StringComparison.Ordinal),
            "A file without marks unexpectedly wrote expression metadata.");
    }

    private static void SaveAndLoadWithMarks()
    {
        var ownerId = Guid.NewGuid();
        var timeId = Guid.NewGuid();
        var mulId = Guid.NewGuid();
        var addId = Guid.NewGuid();
        var mark = new ExpressionOwner(ownerId, "value");
        var graph = new GraphSnapshot(
        [
            new(timeId, new("Time"), "Time", -560, 0, "Float", GraphPortCategory.Parameter) { ExpressionOwner = mark },
            new(mulId, new("Multiply"), "Multiply", -360, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true,
                Parameters: [new("b", "float", JsonSerializer.SerializeToElement(0.5))]) { ExpressionOwner = mark },
            new(addId, new("Add"), "Add", -180, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true,
                Parameters: [new("b", "float", JsonSerializer.SerializeToElement(1.0))]) { ExpressionOwner = mark },
            new(ownerId, GraphNodeKind.OutputProperty, "Output Property", 120, 0, "Float", GraphPortCategory.Parameter,
                Parameters: [new("name", "string", JsonSerializer.SerializeToElement("Pulse"))])
        ],
        [
            new(timeId, mulId, "a", null),
            new(mulId, addId, "a", null),
            new(addId, ownerId, "value", null)
        ]);

        var printed = EffectPrinter.Print(graph);
        var main = printed.Graphs[EffectFile.Main];
        Require(main.Code.All(line => !line.Contains(EffectReader.ExpressionKey, StringComparison.Ordinal)),
            "Owner marks leaked into 'code'.");
        Require(main.Data.Count == 0, $"Owner marks leaked into 'data': {main.Data}");

        var raw = printed.Write();
        var parsedFile = EffectFile.Read(raw);
        var loaded = EffectReader.Read(parsedFile);
        Require(loaded.Problems.Count == 0, $"Loaded graph has problems: {loaded.Problems.FirstOrDefault()}");
        Require(GraphSnapshot.ContentEquals(EffectForm.Of(graph), EffectForm.Of(loaded.Graph)),
            "Graph with expression owner marks did not round-trip identically.");

        var roundText = ExpressionNodes.ToText(loaded.Graph, ownerId, "value", null, loaded.Names);
        Require(roundText == "time() * 0.5 + 1", $"Expected 'time() * 0.5 + 1', got '{roundText}'.");
    }

    private static void DamagedMarksAreDroppedWithoutLosingNodes()
    {
        var ownerId = Guid.NewGuid();
        var exprId = Guid.NewGuid();
        var valid = new GraphSnapshot(
        [
            new(exprId, new("Time"), "Time", -200, 0, "Float", GraphPortCategory.Parameter)
                { ExpressionOwner = new(ownerId, "value") },
            new(ownerId, GraphNodeKind.OutputProperty, "Output Property", 100, 0, "Float", GraphPortCategory.Parameter,
                Parameters: [new("name", "string", JsonSerializer.SerializeToElement("Clock"))])
        ],
        [
            new(exprId, ownerId, "value", null)
        ]);
        var printed = EffectPrinter.Print(valid);
        var exprLineName = printed.Graphs[EffectFile.Main].Layout
            .First(pair => pair.Value is JsonObject obj && obj.ContainsKey(EffectReader.ExpressionKey)).Key;

        void CheckDamaged(string label, Action<EffectGraphText> corrupt, int expectedNodeCount)
        {
            var file = EffectFile.Read(printed.Write());
            corrupt(file.Graphs[EffectFile.Main]);
            var reloaded = EffectReader.Read(EffectFile.Read(file.Write()));
            Require(reloaded.Graph.Nodes.Count == expectedNodeCount,
                $"{label}: expected {expectedNodeCount} nodes, got {reloaded.Graph.Nodes.Count}.");
            Require(reloaded.Graph.Nodes.All(node => node.ExpressionOwner is null),
                $"{label}: damaged mark was not dropped.");
        }

        CheckDamaged("string-mark", main =>
            ((JsonObject)main.Layout[exprLineName]!)[EffectReader.ExpressionKey] = "corrupt", 2);
        CheckDamaged("missing-pin", main =>
            ((JsonObject)((JsonObject)main.Layout[exprLineName]!)[EffectReader.ExpressionKey]!).Remove("pin"), 2);
        CheckDamaged("numeric-pin", main =>
            ((JsonObject)((JsonObject)main.Layout[exprLineName]!)[EffectReader.ExpressionKey]!)["pin"] = 42, 2);
        CheckDamaged("empty-pin-on-named-inputs", main =>
            ((JsonObject)((JsonObject)main.Layout[exprLineName]!)[EffectReader.ExpressionKey]!)["pin"] = "", 2);
        CheckDamaged("unknown-pin", main =>
            ((JsonObject)((JsonObject)main.Layout[exprLineName]!)[EffectReader.ExpressionKey]!)["pin"] = "nonexistentPin", 2);
        CheckDamaged("missing-owner-node", main =>
            ((JsonObject)((JsonObject)main.Layout[exprLineName]!)[EffectReader.ExpressionKey]!)["node"] = "ghostLine", 2);
        CheckDamaged("self-owner", main =>
            ((JsonObject)((JsonObject)main.Layout[exprLineName]!)[EffectReader.ExpressionKey]!)["node"] = exprLineName, 2);

        // Ownership cycle between two nodes in layout: both damaged marks are dropped and both nodes remain.
        var aId = Guid.NewGuid();
        var bId = Guid.NewGuid();
        var addA = new GraphNodeSnapshot(aId, new("Add"), "Add", 0, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true);
        var addB = new GraphNodeSnapshot(bId, new("Add"), "Add", 200, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true);
        var cycleBase = EffectPrinter.Print(new GraphSnapshot([addA, addB], []));
        var cycleJson = EffectFile.Read(cycleBase.Write());
        var cycleMain = cycleJson.Graphs[EffectFile.Main];
        var names = cycleMain.Layout.Select(pair => pair.Key).ToArray();
        ((JsonObject)cycleMain.Layout[names[0]]!)[EffectReader.ExpressionKey] = new JsonObject { ["node"] = names[1], ["pin"] = "a" };
        ((JsonObject)cycleMain.Layout[names[1]]!)[EffectReader.ExpressionKey] = new JsonObject { ["node"] = names[0], ["pin"] = "a" };
        var cycleRead = EffectReader.Read(EffectFile.Read(cycleJson.Write()));
        Require(cycleRead.Graph.Nodes.Count == 2 && cycleRead.Graph.Nodes.All(n => n.ExpressionOwner is null),
            "Cyclic ownership marks were not dropped safely.");
    }

    private static void TextToNodesToText()
    {
        var speedId = Guid.NewGuid();
        var addId = Guid.NewGuid();
        var cameraId = Guid.NewGuid();
        var vecAddId = Guid.NewGuid();
        var baseGraph = new GraphSnapshot(
        [
            new(speedId, GraphNodeKind.Float, "Speed", 0, 0, "Float", GraphPortCategory.Parameter,
                Parameters: [new("value", "float", JsonSerializer.SerializeToElement(3.0))]),
            new(addId, new("Add"), "TargetAdd", 300, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true),
            new(cameraId, new("CurrentCamera"), "Cam", 0, 200, "Matrix", GraphPortCategory.Parameter),
            new(vecAddId, new("Add"), "VecAdd", 300, 200, "Float", GraphPortCategory.Parameter, IsPolymorphic: true,
                Parameters: [new("b", "vector4", JsonSerializer.SerializeToElement(new[] { 1.0, 2.0, 3.0, 4.0 }))])
        ],
        []);
        var lineNames = new Dictionary<Guid, string>
        {
            [speedId] = "speed",
            [addId] = "target",
            [cameraId] = "cam",
            [vecAddId] = "vecTarget"
        };

        GraphSnapshot Apply(GraphSnapshot g, Guid ownerId, string portId, string expr)
        {
            var converted = ExpressionNodes.ToNodes(g, ownerId, portId, expr, null, lineNames);
            var existingIds = ExpressionNodes.CollectOwnedExpressionIds(g.Nodes, ownerId, portId);
            var keptNodes = g.Nodes.Where(n => !existingIds.Contains(n.Id)).Concat(converted.Nodes).ToArray();
            var keptWires = g.Connections.Where(w =>
                !existingIds.Contains(w.SourceNodeId) && !existingIds.Contains(w.TargetNodeId) &&
                !(w.TargetNodeId == ownerId && w.TargetPortId == portId)).Concat(converted.Wires).ToArray();
            return g with { Nodes = keptNodes, Connections = keptWires };
        }

        // Complex expression: one node per operation, nothing collapsed or precalculated.
        var expr1 = "sin(time()) * 0.5 + speed";
        var g1 = Apply(baseGraph, addId, "a", expr1);
        var marked1 = g1.Nodes.Where(n => n.ExpressionOwner == new ExpressionOwner(addId, "a")).ToArray();
        Require(marked1.Length == 4 &&
                marked1.Any(n => n.Kind.Value == "Time") &&
                marked1.Any(n => n.Kind.Value == "Sin") &&
                marked1.Any(n => n.Kind.Value == "Multiply") &&
                marked1.Any(n => n.Kind.Value == "Add"),
            $"Expected 4 distinct operation nodes for '{expr1}', got {marked1.Length}.");
        var text1 = ExpressionNodes.ToText(g1, addId, "a", null, lineNames);
        Require(text1 == expr1, $"Round-trip mismatch: expected '{expr1}', got '{text1}'.");

        // Second pin on the same owner node has an independent expression: standalone literal creates constant node.
        var g2 = Apply(g1, addId, "b", "1.5");
        var marked2a = g2.Nodes.Where(n => n.ExpressionOwner == new ExpressionOwner(addId, "a")).ToArray();
        var marked2b = g2.Nodes.Where(n => n.ExpressionOwner == new ExpressionOwner(addId, "b")).ToArray();
        Require(marked2a.Length == 4, "Setting pin 'b' disturbed pin 'a' nodes.");
        Require(marked2b is [{ Kind: var k }] && k == GraphNodeKind.Float, "Standalone scalar literal did not create a Float node.");
        Require(ExpressionNodes.ToText(g2, addId, "a", null, lineNames) == expr1, "Pin 'a' text changed.");
        Require(ExpressionNodes.ToText(g2, addId, "b", null, lineNames) == "1.5", "Pin 'b' text mismatch.");

        // Standalone existing line reference ('speed') creates a direct wire with 0 extra nodes and round-trips.
        var g3 = Apply(baseGraph, addId, "a", "speed");
        Require(g3.Nodes.Count == baseGraph.Nodes.Count, "Direct node reference unexpectedly added nodes.");
        Require(g3.Connections.Any(w => w.SourceNodeId == speedId && w.TargetNodeId == addId && w.TargetPortId == "a"),
            "Direct node reference did not connect wire.");
        Require(ExpressionNodes.ToText(g3, addId, "a", null, lineNames) == "speed", "Direct wire text mismatch.");

        // Vector expression referencing a non-first output pin and unary minus.
        var g4 = Apply(baseGraph, vecAddId, "a", "-(cam.projection + (1, 2, 3, 4))");
        var text4 = ExpressionNodes.ToText(g4, vecAddId, "a", null, lineNames);
        Require(text4 is not null && text4.Contains("cam.projection", StringComparison.Ordinal),
            $"Expected 'cam.projection' in reconstructed text, got '{text4}'.");
    }

    private static void MistakesReportColumnAndLeaveGraphUnchanged()
    {
        var speedId = Guid.NewGuid();
        var addId = Guid.NewGuid();
        var camId = Guid.NewGuid();
        var sigId = Guid.NewGuid();
        var graph = new GraphSnapshot(
        [
            new(speedId, GraphNodeKind.Float, "Speed", 0, 0, "Float", GraphPortCategory.Parameter,
                Parameters: [new("value", "float", JsonSerializer.SerializeToElement(2.0))]),
            new(addId, new("Add"), "TargetAdd", 200, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true,
                Parameters: [new("a", "float", JsonSerializer.SerializeToElement(0.0)), new("b", "float", JsonSerializer.SerializeToElement(1.0))]),
            new(camId, new("CurrentCamera"), "Cam", 0, 200, "Matrix", GraphPortCategory.Parameter),
            new(sigId, GraphNodeKind.InputSignal, "Hit", 0, 400, "Signal", GraphPortCategory.Signal,
                Parameters: [new("name", "string", JsonSerializer.SerializeToElement("Hit"))])
        ],
        []);
        var names = new Dictionary<Guid, string>
        {
            [speedId] = "speed",
            [addId] = "target",
            [camId] = "cam",
            [sigId] = "Hit"
        };
        var beforeSnapshot = graph;

        void ExpectError(string text, int expectedColumn, string kind)
        {
            LineSyntaxException? caught = null;
            try
            {
                ExpressionNodes.ToNodes(graph, addId, "a", text, null, names);
            }
            catch (LineSyntaxException error)
            {
                caught = error;
            }
            Require(caught is not null, $"{kind}: '{text}' did not fail.");
            Require(caught!.Column == expectedColumn,
                $"{kind}: '{text}' failed at column {caught.Column} instead of {expectedColumn} ({caught.Message}).");
            Require(GraphSnapshot.ContentEquals(graph, beforeSnapshot),
                $"{kind}: graph snapshot changed after error.");
        }

        ExpectError("1 +", 4, "syntax");
        ExpectError("1 + missingVar", 5, "unknown-name");
        ExpectError("bogusCall(1)", 1, "unknown-call");
        ExpectError("sin(badPin: 1)", 5, "unknown-input-pin");
        ExpectError("cam.noSuchOut", 1, "unknown-output-pin");
        ExpectError("sin('abc')", 5, "wrong-literal-type");
        ExpectError("cam.matrix", 1, "wrong-wire-type");
        ExpectError("Hit", 1, "signal-as-value");
        ExpectError("target + 1", 1, "self-reference");
    }

    private static void CompiledPackageMatchesHandBuiltNodes()
    {
        // Expression graph via ExpressionNodes.ToNodes:
        var outId = Guid.NewGuid();
        var baseGraph = new GraphSnapshot(
        [
            new(outId, GraphNodeKind.OutputProperty, "Output Property", 400, 0, "Float", GraphPortCategory.Parameter,
                Parameters: [new("name", "string", JsonSerializer.SerializeToElement("Pulse"))])
        ],
        []);
        var converted = ExpressionNodes.ToNodes(baseGraph, outId, "value", "time() * 0.5 + 1");
        var exprGraph = baseGraph with
        {
            Nodes = [.. baseGraph.Nodes, .. converted.Nodes],
            Connections = [.. converted.Wires]
        };

        // Equivalent graph made by hand with no ExpressionOwner marks (sharing node IDs, since LFXB/LFIO record each node's id):
        var mTime = converted.Nodes.Single(node => node.Kind.Value == "Time").Id;
        var mMul = converted.Nodes.Single(node => node.Kind.Value == "Multiply").Id;
        var mAdd = converted.Nodes.Single(node => node.Kind.Value == "Add").Id;
        var mOut = outId;
        var manualGraph = new GraphSnapshot(
        [
            new(mOut, GraphNodeKind.OutputProperty, "Output Property", 400, 0, "Float", GraphPortCategory.Parameter,
                Parameters: [new("name", "string", JsonSerializer.SerializeToElement("Pulse"))]),
            new(mTime, new("Time"), "Time", -300, 0, "Float", GraphPortCategory.Parameter),
            new(mMul, new("Multiply"), "Multiply", -120, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true,
                Parameters: [new("b", "float", JsonSerializer.SerializeToElement(0.5))]),
            new(mAdd, new("Add"), "Add", 100, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true,
                Parameters: [new("b", "float", JsonSerializer.SerializeToElement(1.0))])
        ],
        [
            new(mTime, mMul, "a", null),
            new(mMul, mAdd, "a", null),
            new(mAdd, mOut, "value", null)
        ]);

        var (exprFiles, exprErr) = CompilePackages(exprGraph);
        var (manualFiles, manualErr) = CompilePackages(manualGraph);
        Require(exprErr is null, $"Expression graph compile error: {exprErr}");
        Require(manualErr is null, $"Manual graph compile error: {manualErr}");
        Require(exprFiles.Keys.SequenceEqual(manualFiles.Keys), "Compiled package file sets differ.");
        foreach (var (name, bytes) in exprFiles)
            Require(bytes.AsSpan().SequenceEqual(manualFiles[name]), $"Compiled package '{name}' bytes differ from hand-built graph.");
    }

    private static (SortedDictionary<string, byte[]> Files, string? Error) CompilePackages(GraphSnapshot graph)
    {
        var files = new SortedDictionary<string, byte[]>(StringComparer.Ordinal);
        try
        {
            var resolved = new GroupCompilationResolver([], false).Resolve(graph, "expression-nodes.lfxproj") with
            {
                ResourceIdentities = graph.ResourceIdentities,
                TargetEngines = graph.TargetEngines,
                SortGroups = graph.SortGroups,
                LodLevels = graph.LodLevels,
                AssetId = graph.AssetId
            };
            foreach (var package in EnginePackageExport.Compile(resolved, "effect"))
            {
                files[package.FileName] = package.Bytes;
                foreach (var library in package.Libraries) files[library.FileName] = library.Bytes;
            }
            return (files, null);
        }
        catch (InvalidDataException error)
        {
            return ([], error.Message);
        }
    }

    private static void WorkspaceSetChangeRemoveUndoRedo()
    {
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var add = workspace.CreateNode(new GraphNodeKind("Add"), 300, 100, isPolymorphic: true);
        var literalA = JsonSerializer.SerializeToElement(2.5);
        workspace.SetParameter(add, "a", literalA);
        workspace.SetParameter(add, "b", JsonSerializer.SerializeToElement(1.0));

        var initialSnapshot = workspace.CreateSnapshot();

        // Set expression (1 undo step)
        workspace.SetExpression(add, "a", "time() * 0.5 + 1");
        Require(workspace.GetExpressionText(add, "a") == "time() * 0.5 + 1", "SetExpression text mismatch.");
        var setExprIds = workspace.Nodes.Where(n => n.ExpressionOwner == new ExpressionOwner(add.Id, "a")).Select(n => n.Id).ToHashSet();
        Require(setExprIds.Count == 3, $"Expected 3 marked nodes after SetExpression, got {setExprIds.Count}.");
        var afterSetSnapshot = workspace.CreateSnapshot();

        // Mistake leaves workspace and history untouched
        LineSyntaxException? syntaxError = null;
        try { workspace.SetExpression(add, "a", "missingVar + 1"); }
        catch (LineSyntaxException error) { syntaxError = error; }
        Require(syntaxError is { Column: 1 }, "Expected column 1 error on mistake.");
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), afterSetSnapshot),
            "Workspace changed despite failed SetExpression.");

        // Undo Set -> exact initial snapshot (literal value restored, nodes & wires gone)
        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), initialSnapshot),
            "Undo of SetExpression did not restore exact state.");

        // Redo Set -> exact set snapshot (nodes, wires, literal value, marks restored)
        workspace.History.Redo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), afterSetSnapshot),
            "Redo of SetExpression did not restore exact state.");

        // Replace expression with SetExpression (1 undo step)
        workspace.SetExpression(add, "a", "sin(time())");
        Require(workspace.GetExpressionText(add, "a") == "sin(time())", "SetExpression replacement text mismatch.");
        var afterChangeSnapshot = workspace.CreateSnapshot();
        Require(workspace.Nodes.Count(n => n.ExpressionOwner == new ExpressionOwner(add.Id, "a")) == 2,
            "SetExpression did not replace previous expression nodes.");

        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), afterSetSnapshot),
            "Undo of replacement SetExpression did not restore previous expression exactly.");

        workspace.History.Redo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), afterChangeSnapshot),
            "Redo of replacement SetExpression did not restore new expression exactly.");

        // Remove expression with literal value (1 undo step)
        var restoredLiteral = JsonSerializer.SerializeToElement(7.25);
        workspace.RemoveExpression(add, "a", restoredLiteral);
        Require(workspace.Nodes.Count(n => n.ExpressionOwner is not null) == 0, "RemoveExpression left marked nodes behind.");
        Require(workspace.Connections.All(c => c.Target != add || c.TargetPortId != "a"), "RemoveExpression left wire behind.");
        Require(add.GetParameterValue(add.Definition.Parameters.First(p => p.Id == "a")).GetDouble() == 7.25,
            "RemoveExpression did not apply literal value.");
        var afterRemoveSnapshot = workspace.CreateSnapshot();

        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), afterChangeSnapshot),
            "Undo of RemoveExpression did not restore nodes, wires, literal value, and marks.");

        workspace.History.Redo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), afterRemoveSnapshot),
            "Redo of RemoveExpression did not remove expression cleanly.");
    }

    private static void WorkspaceCopyCutPasteDelete()
    {
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var owner = workspace.CreateNode(new GraphNodeKind("Add"), 300, 100, isPolymorphic: true);
        workspace.SetExpression(owner, "a", "time() * 2 + 1");

        // Copy -> serialize through GraphClipboard -> Paste
        workspace.SelectNode(owner);
        var copiedSnapshot = workspace.CreateSelectionSnapshot();
        Require(copiedSnapshot.Nodes.Count == 4, $"Copy snapshot should include owner + 3 expression nodes, got {copiedSnapshot.Nodes.Count}.");
        var clipboardText = GraphClipboard.Write(copiedSnapshot);
        var readBack = GraphClipboard.Read(clipboardText, out _) ?? throw new InvalidOperationException("Clipboard read returned null.");
        workspace.PasteSnapshot(readBack, 600, 100);
        Require(workspace.ConnectionStatus == LocalizationService.Shared.Get("Messages.NodesPasted", 1),
            $"Paste status should count only visible nodes (1), got '{workspace.ConnectionStatus}'.");

        var owners = workspace.Nodes.Where(n => !n.IsExpressionNode && n.Definition.Kind.Value == "Add").ToArray();
        Require(owners.Length == 2, $"Expected 2 Add owners after paste, got {owners.Length}.");
        var pastedOwner = owners.Single(n => n.Id != owner.Id);
        var originalExpr = workspace.Nodes.Where(n => n.ExpressionOwner?.NodeId == owner.Id).ToArray();
        var pastedExpr = workspace.Nodes.Where(n => n.ExpressionOwner?.NodeId == pastedOwner.Id).ToArray();
        Require(originalExpr.Length == 3 && pastedExpr.Length == 3, "Pasted copy did not receive its own 3 marked nodes.");
        Require(pastedExpr.Select(n => n.Id).Intersect(originalExpr.Select(n => n.Id)).Any() == false,
            "Pasted expression nodes reused original IDs.");
        Require(workspace.GetExpressionText(pastedOwner, "a") == "time() * 2 + 1",
            "Pasted owner expression text mismatch.");

        // Delete owner deletes its expression nodes; Undo restores them
        var countBeforeDelete = workspace.Nodes.Count;
        workspace.DeleteNode(pastedOwner);
        Require(workspace.Nodes.Count == countBeforeDelete - 4, "Deleting owner did not delete all 3 of its expression nodes.");
        Require(workspace.Nodes.All(n => n.ExpressionOwner?.NodeId != pastedOwner.Id), "Orphaned marked nodes remained after deleting owner.");
        workspace.History.Undo();
        Require(workspace.Nodes.Count == countBeforeDelete && workspace.Nodes.Count(n => n.ExpressionOwner?.NodeId == pastedOwner.Id) == 3,
            "Undo of DeleteNode did not restore owner + expression nodes.");
        pastedOwner = workspace.GetNode(pastedOwner.Id);

        // Cut (Copy + DeleteSelection) then Paste
        workspace.SelectNode(pastedOwner);
        var cutText = GraphClipboard.Write(workspace.CreateSelectionSnapshot());
        workspace.DeleteSelection();
        Require(workspace.Nodes.All(n => n.Id != pastedOwner.Id && n.ExpressionOwner?.NodeId != pastedOwner.Id),
            "Cut (DeleteSelection) did not remove owner and its expression nodes.");
        var fromCut = GraphClipboard.Read(cutText, out _)!;
        workspace.PasteSnapshot(fromCut, 900, 100);
        var repastedOwner = workspace.Nodes.Single(n => !n.IsExpressionNode && n.Definition.Kind.Value == "Add" && n.Id != owner.Id);
        Require(workspace.Nodes.Count(n => n.ExpressionOwner?.NodeId == repastedOwner.Id) == 3,
            "Paste after Cut did not restore owner expression nodes with new owner mark.");
    }

    private static void WorkspaceHidesOnlyMarkedCards()
    {
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var visibleSpeed = workspace.CreateNode(GraphNodeKind.Float, 0, 0);
        workspace.RenameNode(visibleSpeed, "Speed");
        var owner = workspace.CreateNode(new GraphNodeKind("Add"), 300, 0, isPolymorphic: true);
        Require(workspace.TryConnectNodes(visibleSpeed, owner, out var wireError, targetPortId: "b"), wireError ?? "Failed to wire Speed.");
        workspace.SetExpression(owner, "a", "speed * 0.5 + 1");

        Require(!visibleSpeed.IsExpressionNode && !owner.IsExpressionNode, "Ordinary nodes reported IsExpressionNode == true.");
        var hidden = workspace.Nodes.Where(n => n.IsExpressionNode).ToArray();
        Require(hidden.Length == 2, $"Expected 2 hidden expression nodes in Nodes, got {hidden.Length}.");

        // ForegroundNodes lists visible cards only; Nodes & Connections hide nothing else.
        Require(workspace.ForegroundNodes.Contains(visibleSpeed) && workspace.ForegroundNodes.Contains(owner),
            "Ordinary nodes were hidden from ForegroundNodes.");
        Require(hidden.All(n => !workspace.ForegroundNodes.Contains(n)),
            "Marked expression nodes appeared in ForegroundNodes.");
        Require(workspace.Nodes.Count == 4 && workspace.ForegroundNodes.Count == 2,
            $"Expected 4 total nodes and 2 ForegroundNodes, got {workspace.Nodes.Count} and {workspace.ForegroundNodes.Count}.");
        Require(workspace.Connections.Count == 4,
            $"Connections should remain unhidden/intact (expected 4, got {workspace.Connections.Count}).");
    }

    private static void WorkspaceRemovesExpressionOnWireEditsAndRestoresOnUndo()
    {
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var externalSource = workspace.CreateNode(GraphNodeKind.Float, 0, 0);
        var owner = workspace.CreateNode(new GraphNodeKind("Add"), 300, 0, isPolymorphic: true);
        workspace.SetExpression(owner, "a", "time() * 0.5 + 1");
        var withExpression = workspace.CreateSnapshot();
        Require(workspace.Nodes.Count(n => n.IsExpressionNode) == 3, "Expected 3 marked expression nodes.");

        // Replacing owner's input wire removes expression nodes in 1 undo step.
        Require(workspace.TryConnectNodes(externalSource, owner, out var replaceError, targetPortId: "a", replaceExisting: true),
            replaceError ?? "Failed to replace input wire.");
        Require(workspace.Nodes.All(n => !n.IsExpressionNode), "Replacing owner input wire left marked nodes behind.");
        Require(workspace.Nodes.Count == 2, $"Expected 2 remaining nodes after replacing wire, got {workspace.Nodes.Count}.");
        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), withExpression),
            "Undo after replacing owner input wire did not restore expression nodes.");

        // Disconnecting owner's input wire deletes expression nodes in 1 undo step.
        var ownerWire = workspace.Connections.Single(c => c.Target == owner && c.TargetPortId == "a");
        workspace.DisconnectConnection(ownerWire);
        Require(workspace.Nodes.All(n => !n.IsExpressionNode), "Disconnecting owner input wire left marked nodes behind.");
        Require(workspace.Nodes.Count == 2, $"Expected 2 remaining nodes after disconnect, got {workspace.Nodes.Count}.");
        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), withExpression),
            "Undo after disconnecting owner input wire did not restore expression nodes.");

        // Selecting and deleting owner's input wire also deletes expression nodes in 1 undo step.
        ownerWire = workspace.Connections.Single(c => c.Target == owner && c.TargetPortId == "a");
        workspace.SelectConnection(ownerWire);
        workspace.DeleteSelection();
        Require(workspace.Nodes.All(n => !n.IsExpressionNode), "Deleting selected wire left marked nodes behind.");
        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), withExpression),
            "Undo after deleting selected wire did not restore expression nodes.");

        // Reroute insertion on an expression wire is refused and leaves nothing stranded.
        ownerWire = workspace.Connections.Single(c => c.Target == owner && c.TargetPortId == "a");
        Require(workspace.InsertRerouteOnConnection(ownerWire, 150, 0) is null,
            "InsertRerouteOnConnection should refuse hidden expression wires.");
        Require(workspace.Nodes.Count(n => n.IsExpressionNode) == 3, "Refused reroute modified expression nodes.");

        // Grouping a selection moves owner and marked expression nodes into the new Graph Group cleanly.
        workspace.SelectNode(owner);
        Require(workspace.GroupSelection(), "GroupSelection failed when owner had an internal expression.");
        Require(workspace.Nodes.All(n => n.Id != owner.Id && !n.IsExpressionNode),
            "GroupSelection left owner or expression nodes outside the new group.");
        var groupNode = workspace.Nodes.Single(n => n.IsGraphGroup);
        Require(groupNode.ChildGraph is not null &&
                groupNode.ChildGraph.Nodes.Count == 4 &&
                groupNode.ChildGraph.Nodes.Count(n => n.ExpressionOwner is not null) == 3,
            "Grouped child graph did not receive owner and its 3 marked expression nodes.");
        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), withExpression),
            "Undo of GroupSelection did not restore outer expression nodes.");
        owner = workspace.GetNode(owner.Id);

        // An expression that reads a card outside the selection keeps its text: the value comes in by a pin with the name of that card.
        workspace.RenameNode(workspace.GetNode(externalSource.Id), "Speed");
        workspace.SetExpression(owner, "a", "speed * 0.5");
        workspace.SelectNode(owner);
        var outside = workspace.CreateSnapshot();
        Require(workspace.GroupSelection(), "GroupSelection failed when an expression reads a node outside the selection: " + workspace.ConnectionStatus);
        groupNode = workspace.Nodes.Single(n => n.IsGraphGroup);
        Require(groupNode.Definition.InputPorts!.Single().Name == "Speed" && groupNode.ChildGraph!.Nodes.Count(n => n.ExpressionOwner is not null) == 1 &&
                workspace.Connections.Any(wire => wire.Source.Id == externalSource.Id && wire.Target.Id == groupNode.Id),
            "The value that the expression reads does not come in by a pin with its name.");
        workspace.History.Undo();
        Require(GraphSnapshot.ContentEquals(workspace.CreateSnapshot(), outside), "Undo of GroupSelection did not restore the expression.");
        owner = workspace.GetNode(owner.Id);

        // MoveNodesIntoGraph moves owner and marked expression nodes into a target group cleanly.
        var container = workspace.CreateNode(GraphNodeKind.GraphGroup, 500, 0);
        workspace.SetExpression(owner, "a", "time() * 0.5");
        Require(workspace.MoveNodesIntoGraph([owner], container),
            "MoveNodesIntoGraph failed to move owner with expression.");
        Require(workspace.Nodes.All(n => n.Id != owner.Id && !n.IsExpressionNode),
            "MoveNodesIntoGraph left owner or marked nodes on the outer canvas.");
        container = workspace.GetNode(container.Id);   // the edit makes the cards anew
        Require(container.ChildGraph is not null && container.ChildGraph.Nodes.Count(n => n.ExpressionOwner is not null) == 2,
            "Target group did not receive moved expression nodes.");
        workspace.History.Undo();
        Require(workspace.Nodes.Count(n => n.IsExpressionNode) == 2 && workspace.Nodes.Any(n => n.Id == owner.Id),
            "Undo of MoveNodesIntoGraph did not restore owner and marked nodes.");
    }

    private static void DroppedMarksFollowSingleRuleAndViewUpdates()
    {
        // Rule 2 & 3: GraphValidator accepts snapshots without throwing on invalid marks,
        // and DropInvalidMarks turns unreachable/dangling marks into ordinary visible nodes.
        var ownerId = Guid.NewGuid();
        var strayId = Guid.NewGuid();
        var invalidSnapshot = new GraphSnapshot(
        [
            new(strayId, GraphNodeKind.Float, "Stray", 0, 0, "Float", GraphPortCategory.Parameter)
                { ExpressionOwner = new(ownerId, "nonexistent") },
            new(ownerId, new("Add"), "Owner", 200, 0, "Float", GraphPortCategory.Parameter, IsPolymorphic: true)
        ],
        []);
        GraphValidator.Validate(invalidSnapshot);
        var normalized = ExpressionNodes.DropInvalidMarks(invalidSnapshot);
        Require(normalized.Nodes.Count == 2 && normalized.Nodes.All(n => n.ExpressionOwner is null),
            "DropInvalidMarks did not drop invalid mark while keeping all nodes.");

        // Real edit that removes owner's input pin (deleting a Graph Group boundary input):
        // mark is dropped, hidden cards appear in ForegroundNodes, and Undo hides them again.
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var group = workspace.CreateNode(GraphNodeKind.GraphGroup, 300, 0);
        var inline = workspace.OpenInlineGraph(group);
        var boundaryInput = inline.CreateNode(new GraphNodeKind("GroupInputFloat"), 0, 0);
        var inputPortId = GroupBoundarySchema.InputPortId(boundaryInput.Id);

        workspace.SetExpression(group, inputPortId, "time() * 0.5 + 1");
        var markedNodes = workspace.Nodes.Where(n => n.IsExpressionNode).ToArray();
        Require(markedNodes.Length == 3, "Expected 3 hidden expression nodes targeting group boundary input.");
        Require(markedNodes.All(n => !workspace.ForegroundNodes.Contains(n)),
            "Marked nodes were visible in ForegroundNodes before pin removal.");

        inline.DeleteNode(boundaryInput);
        Require(workspace.Nodes.All(n => !n.IsExpressionNode),
            "Removing owner boundary pin left stale ExpressionOwner marks behind.");
        Require(markedNodes.All(n => workspace.Nodes.Any(live => live.Id == n.Id && !live.IsExpressionNode) &&
                                     workspace.ForegroundNodes.Any(fg => fg.Id == n.Id)),
            "Dropped-mark nodes did not become visible in ForegroundNodes.");

        workspace.History.Undo();
        var restoredMarked = workspace.Nodes.Where(n => n.IsExpressionNode).ToArray();
        Require(restoredMarked.Length == 3 &&
                restoredMarked.All(n => !workspace.ForegroundNodes.Contains(n)),
            "Undo after pin removal did not hide restored expression nodes from ForegroundNodes again.");

        // Partial chain break: removing wire between mul -> add keeps add marked (it still reaches group)
        // while dropping marks on time and mul so only those two appear in ForegroundNodes.
        var beforeChainBreak = workspace.CreateSnapshot();
        var addNode = workspace.Nodes.Single(n => n.IsExpressionNode && n.Definition.Kind.Value == "Add");
        var brokenChain = beforeChainBreak with
        {
            Connections = beforeChainBreak.Connections.Where(c => c.TargetNodeId != addNode.Id).ToArray()
        };
        workspace.History.Execute(new ReplaceGraphSnapshotCommand(workspace, beforeChainBreak, brokenChain, "Break middle wire"));
        Require(workspace.Nodes.Count(n => n.IsExpressionNode) == 1 &&
                workspace.Nodes.Single(n => n.IsExpressionNode).Id == addNode.Id,
            "Partial chain break did not keep downstream reachable mark and drop unreachable upstream marks.");
        Require(workspace.ForegroundNodes.Count(fg => markedNodes.Any(m => m.Id == fg.Id)) == 2,
            "Dropped upstream expression nodes did not appear in ForegroundNodes.");
        workspace.History.Undo();
        Require(workspace.Nodes.Count(n => n.IsExpressionNode) == 3 &&
                workspace.Nodes.Where(n => n.IsExpressionNode).All(n => !workspace.ForegroundNodes.Contains(n)),
            "Undo of partial chain break did not hide upstream expression nodes again.");

        // Direct ExpressionOwner mutation on an existing GraphNodeViewModel also updates ForegroundNodes and undo hides it.
        var directTarget = workspace.Nodes.First(n => n.IsExpressionNode);
        directTarget.ExpressionOwner = null;
        Require(workspace.ForegroundNodes.Contains(directTarget),
            "Dropping ExpressionOwner on existing node did not add it to ForegroundNodes.");
        directTarget.ExpressionOwner = new(group.Id, inputPortId);
        Require(!workspace.ForegroundNodes.Contains(directTarget),
            "Restoring ExpressionOwner on existing node did not remove it from ForegroundNodes.");
    }

    private static void WorkspaceHistoryTextUsesLocalization()
    {
        var previousLanguage = LocalizationService.Shared.SelectedLanguage;
        try
        {
            LocalizationService.Shared.SelectedLanguage =
                LocalizationService.Shared.Languages.Single(language => language.Id == "en");
            var setEn = LocalizationService.Shared.Get("Messages.History.SetExpression");
            var removeEn = LocalizationService.Shared.Get("Messages.History.RemoveExpression");
            Require(setEn == "Set expression" && removeEn == "Remove expression",
                $"Unexpected EN history texts: '{setEn}', '{removeEn}'.");

            LocalizationService.Shared.SelectedLanguage =
                LocalizationService.Shared.Languages.Single(language => language.Id == "ja");
            var setJa = LocalizationService.Shared.Get("Messages.History.SetExpression");
            var removeJa = LocalizationService.Shared.Get("Messages.History.RemoveExpression");
            Require(!string.IsNullOrWhiteSpace(setJa) && setJa != "Messages.History.SetExpression" && setJa != setEn &&
                    !string.IsNullOrWhiteSpace(removeJa) && removeJa != "Messages.History.RemoveExpression" && removeJa != removeEn,
                $"Missing JA translations for expression history keys: '{setJa}', '{removeJa}'.");

            using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            var speed = workspace.CreateNode(GraphNodeKind.Float, 0, 0);
            workspace.RenameNode(speed, "Speed");
            var add = workspace.CreateNode(new GraphNodeKind("Add"), 200, 0, isPolymorphic: true);
            workspace.SetExpression(add, "a", "speed");
            Require(workspace.History.CurrentDescription == setJa,
                $"Expected localized history description '{setJa}', got '{workspace.History.CurrentDescription}'.");

            workspace.SetExpression(add, "a", "time() + 1");
            Require(workspace.History.CanUndo, "SetExpression did not push undo entry.");
            Require(workspace.History.CurrentDescription == setJa,
                $"Expected localized history description '{setJa}', got '{workspace.History.CurrentDescription}'.");

            workspace.RemoveExpression(add, "a", JsonSerializer.SerializeToElement(2.0));
            Require(workspace.History.CurrentDescription == removeJa,
                $"Expected localized history description '{removeJa}', got '{workspace.History.CurrentDescription}'.");
        }
        finally
        {
            LocalizationService.Shared.SelectedLanguage = previousLanguage;
        }
    }

    private static void ExpressionWiresHiddenAndExternalInputsExposed()
    {
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var speed = workspace.CreateNode(GraphNodeKind.Float, 0, 0);
        workspace.RenameNode(speed, "Speed");
        var owner = workspace.CreateNode(new GraphNodeKind("Add"), 300, 0, isPolymorphic: true);
        var plainTarget = workspace.CreateNode(new GraphNodeKind("Multiply"), 300, 200, isPolymorphic: true);
        Require(workspace.TryConnectNodes(speed, plainTarget, out var plainErr, targetPortId: "a"), plainErr ?? "Plain wire failed.");

        // Two marked nodes reading the same ordinary node 'Speed' for the same owner input ('a'):
        // ExpressionInputWires must list (Speed, null, owner, 'a') only once.
        workspace.SetExpression(owner, "a", "speed * speed + 1");

        Require(workspace.ExpressionInputWires.Count == 1,
            $"Expected 1 deduplicated ExpressionInputWire entry, got {workspace.ExpressionInputWires.Count}.");
        var inputWire = workspace.ExpressionInputWires[0];
        Require(inputWire == new ExpressionInputWire(speed, null, owner, "a"),
            $"Unexpected ExpressionInputWire entry: {inputWire}.");

        // All wires to or from marked nodes are hidden from hit-testing and marquee selection.
        var expressionWires = workspace.Connections.Where(c => c.Source.IsExpressionNode || c.Target.IsExpressionNode).ToArray();
        Require(expressionWires.Length == 4, $"Expected 4 expression-adjacent wires, got {expressionWires.Length}.");
        foreach (var wire in expressionWires)
        {
            var mid = new Point((wire.StartPoint.X + wire.EndPoint.X) * 0.5, (wire.StartPoint.Y + wire.EndPoint.Y) * 0.5);
            var hit = GraphSceneLayer.HitTestConnection(workspace, mid, tolerance: 200);
            Require(hit is null || (!hit.Source.IsExpressionNode && !hit.Target.IsExpressionNode),
                "HitTestConnection returned a wire attached to a marked expression node.");
            Require(!GraphSceneLayer.IntersectsConnection(wire, new Rect(-2000, -2000, 4000, 4000)),
                "IntersectsConnection matched a wire attached to a marked expression node.");
        }

        // Ordinary wire remains hit-testable and selectable, and IncidentConnections excludes hidden expression wires.
        var plainWire = workspace.Connections.Single(c => !c.Source.IsExpressionNode && !c.Target.IsExpressionNode);
        var plainMid = new Point((plainWire.StartPoint.X + plainWire.EndPoint.X) * 0.5, (plainWire.StartPoint.Y + plainWire.EndPoint.Y) * 0.5);
        Require(ReferenceEquals(GraphSceneLayer.HitTestConnection(workspace, plainMid, tolerance: 200), plainWire),
            "Ordinary wire could not be hit-tested.");
        Require(GraphSceneLayer.IntersectsConnection(plainWire, new Rect(-2000, -2000, 4000, 4000)),
            "Ordinary wire did not intersect selection rect.");
        workspace.SelectNode(speed);
        Require(workspace.IncidentConnections.SequenceEqual([plainWire]),
            "IncidentConnections included hidden expression wires for Speed.");
        workspace.SelectNode(owner);
        Require(workspace.IncidentConnections.Count == 0,
            "IncidentConnections included hidden expression wires for owner.");

        // Removing expression clears ExpressionInputWires, Undo restores it.
        workspace.RemoveExpression(owner, "a", JsonSerializer.SerializeToElement(1.0));
        Require(workspace.ExpressionInputWires.Count == 0, "ExpressionInputWires did not clear after RemoveExpression.");
        workspace.History.Undo();
        Require(workspace.ExpressionInputWires.Count == 1, "Undo did not restore ExpressionInputWires.");
    }

    private static void UiQueriesExcludeExpressionNodes()
    {
        using var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var speed = workspace.CreateNode(GraphNodeKind.Float, 0, 0);
        workspace.RenameNode(speed, "Speed");
        var owner = workspace.CreateNode(new GraphNodeKind("Add"), 300, 0, isPolymorphic: true);
        workspace.SetExpression(owner, "a", "speed * 0.5 + 1");

        var hiddenIds = workspace.Nodes.Where(n => n.IsExpressionNode).Select(n => n.Id).ToHashSet();
        Require(hiddenIds.Count == 2, "Expected 2 marked expression nodes.");

        // Outliner excludes expression nodes even without filter or during search.
        var outliner = new OutlinerViewModel(new ActiveGraphProvider(workspace));
        Require(outliner.Nodes.Select(n => n.Id).All(id => !hiddenIds.Contains(id)),
            "Outliner included marked expression nodes.");
        outliner.SearchText = "Multiply";
        Require(outliner.Nodes.Count == 0,
            "Outliner search matched hidden Multiply expression node.");

        // Global search node enumeration excludes expression nodes.
        var searchNodes = AnythingSearchWindow.Nodes(workspace.CreateSnapshot(), []).Select(item => item.Node.Id).ToArray();
        Require(searchNodes.Length == 2 && searchNodes.All(id => !hiddenIds.Contains(id)),
            "Search included marked expression nodes.");

        // Select all / SetSelection(Nodes) selects only ordinary cards, and deleting them leaves IsGraphEmpty true.
        workspace.SetSelection(workspace.Nodes);
        Require(workspace.SelectionCount == 2 && workspace.SelectedNodes.All(n => !n.IsExpressionNode),
            "Selecting all nodes included hidden expression nodes.");
        Require(!workspace.IsGraphEmpty, "Graph with ordinary nodes reported IsGraphEmpty == true.");
        workspace.DeleteSelection();
        Require(workspace.IsGraphEmpty && workspace.Nodes.Count == 0,
            "Deleting all selected visible nodes did not remove expression nodes or update IsGraphEmpty.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
