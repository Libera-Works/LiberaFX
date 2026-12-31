using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using Avalonia.Controls;
using Avalonia.Threading;
using Avalonia.VisualTree;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Samples;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.Views.Graph;
using LiberaFx.Views.Panels;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Tests;

public static class GraphConversionRegistryTests
{
    public static void Run()
    {
        VerifyExactTypesAndNamedOutputs();
        VerifyExplicitEditorWorkflow();
        VerifyInteractiveAutoConversion();
        VerifyAutomaticConversionsAreNotListed();
        VerifyExternalDefinitions();
    }

    private static void VerifyExactTypesAndNamedOutputs()
    {
        var registry = new GraphConversionRegistry(GraphNodeDefinition.Core);
        Require(registry.Resolve("FloatX4", "Color") is
            { Status: GraphConversionStatus.Unique, Candidates: [{ Node.Kind.Value: "Vector4ToColor" }] },
            "Color conversion must be discovered from its external node definition.");
        Require(registry.Resolve("Matrix", "Color").Status == GraphConversionStatus.Missing &&
                registry.Resolve("Color", "Matrix").Status == GraphConversionStatus.Missing &&
                registry.Resolve("Quaternion", "FloatX4").Status == GraphConversionStatus.Missing,
            "Semantic types must never be treated as compatible by component width.");
        var channels = registry.Resolve("FloatX3", "Float");
        Require(channels.Status == GraphConversionStatus.Ambiguous &&
                channels.Candidates.Select(rule => rule.OutputPortId).ToHashSet().SetEquals(["x", "y", "z"]),
            "A Break conversion must require explicit selection of its persistent output ID.");
    }

    private static void VerifyExplicitEditorWorkflow()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var source = workspace.CreateNode(GraphNodeKind.FloatX4);
        var consumer = workspace.CreateNode(GraphNodeKind.ColorToVector4);
        Require(!workspace.TryConnectNodes(source, consumer, out var error, "a") &&
                error!.Contains("Vector4ToColor") && workspace.Nodes.Count == 2 &&
                workspace.Connections.Count == 0,
            "A registered conversion must be suggested, never inserted implicitly.");
        var invalid = workspace.CreateSnapshot() with
        { Connections = [new(source.Id, consumer.Id, "a")] };
        var diagnostic = GraphTypeDiagnostics.Analyze(invalid).Single();
        Require(diagnostic.Conversion.Status == GraphConversionStatus.Unique,
            "Stored incompatible edges must retain actionable conversion diagnostics.");
        try
        {
            VfxProgram.Compile(invalid);
            throw new InvalidOperationException("Compilation silently converted an incompatible edge.");
        }
        catch (InvalidDataException ex)
        {
            Require(ex.Message.Contains("Vector4ToColor"),
                "Compilation must explain which explicit conversion is required.");
        }

        var converter = workspace.CreateNode(GraphNodeKind.Vector4ToColor);
        Require(workspace.TryConnectNodes(source, converter, out _, "a") &&
                workspace.TryConnectNodes(converter, consumer, out _, "a") &&
                workspace.TypeProblems.Count == 0,
            "An explicitly authored conversion must connect and clear type diagnostics.");
        Require(workspace.History.Undo() && workspace.Connections.Count == 1 &&
                workspace.History.Redo() && workspace.Connections.Count == 2,
            "Conversion connections must use the existing undoable graph commands.");
        var snapshot = workspace.CreateSnapshot();
        var program = VfxProgram.Compile(snapshot);
        Require(program.TypedInstructions.Single(item => item.NodeId == converter.Id).Opcode ==
                VfxOpcode.Vector4ToColor && GraphSnapshot.ContentEquals(snapshot, workspace.CreateSnapshot()),
            "Compilation must execute the explicit node without rewriting the authored graph.");
        using (var stream = new MemoryStream())
        {
            new ProjectFileService().SaveAsync(stream, workspace).GetAwaiter().GetResult();
            stream.Position = 0;
            Require(SavedGraph.Same(snapshot,
                ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph),
                "Explicit conversion identity must survive project/history persistence.");
        }

        var catalog = new NodeCatalogViewModel(new ActiveGraphProvider(workspace));
        var entry = catalog.Groups.SelectMany(group => group.Nodes).Single(node =>
            node.KindName == "BreakVector4");
        Require(entry.HasConversions && entry.ConversionDescription.Contains("Vector4") &&
                entry.ConversionDescription.Contains("Scalar"),
            "Conversion signatures must be discoverable in the node catalog.");
        var view = new NodeCatalogView { DataContext = catalog };
        var window = new Window { Content = view, Width = 400, Height = 600 };
        window.Show();
        try
        {
            catalog.SearchText = entry.OriginalName;
            Dispatcher.UIThread.RunJobs();
            Require(view.GetVisualDescendants().OfType<TextBlock>().Any(text =>
                text.IsEffectivelyVisible && text.Text == entry.ConversionDescription),
                "The actual catalog view must display the conversion signature.");
        }
        finally { window.Close(); }
    }

    /// <summary>#361: a node that a wire inserts by itself is in no list for choosing a node; the search at the loose end of a wire has it.</summary>
    private static void VerifyAutomaticConversionsAreNotListed()
    {
        var hidden = GraphNodeDefinition.Core.Where(node => !GraphPolymorphism.IsHiddenVariant(node.Kind) && !BoundaryTypes.IsVariant(node.Kind))
            .Except(GraphConversionRegistry.Offered(GraphNodeDefinition.Core)).Select(node => node.Kind.Value).ToHashSet();
        Require(hidden.Remove("GpuParticle"), "A Particle card has Runs on, so the old GPU Particle is not offered (#562).");
        // The cards for one attribute of a particle; a wire's end does not offer them either.
        string[] attributes = ["CpuParticleAge", "CpuParticleColor", "CpuParticleId", "CpuParticleLife", "CpuParticlePosition", "CpuParticleSeed",
            "CpuParticleSetAge", "CpuParticleSetColor", "CpuParticleSetLife", "CpuParticleSetPosition", "CpuParticleSetSize", "CpuParticleSetVelocity",
            "CpuParticleSize", "CpuParticleStepDelta", "CpuParticleVelocity"];
        Require(attributes.All(GraphNodeDefinition.AuthoringCore.Select(node => node.TypeName).Contains) && attributes.All(hidden.Contains),
            "Particle Stage Input and Output stand for the cards of one attribute.");
        foreach (var kind in attributes)
        {
            var definition = GraphNodeDefinition.Find(new(kind))!;
            var stage = GraphNodeDefinition.Find(new(kind.StartsWith("CpuParticleSet", StringComparison.Ordinal) ? "CpuParticleAttributesOutput" : "CpuParticleAttributesInput"))!;
            Require(stage.Keywords.Contains(definition.Name), $"The search for '{definition.Name}' finds {stage.Name}.");
        }
        // Branch stands for Quality Branch (BranchTests).
        Require(hidden.Except(attributes).Except(["QualityBranch"]).ToHashSet().SetEquals(["BoolToFloat", "ColorToVector4", "FloatToInt32", "Int32ToFloat", "ScalarToVector2", "ScalarToVector3",
                "ScalarToVector4", "Vector2ToVector3", "Vector2ToVector4", "Vector3ToVector2", "Vector3ToVector4", "Vector4ToColor",
                "Vector4ToVector2", "Vector4ToVector3"]),
            "Only conversions that a wire inserts by itself may be left out of the lists: " + string.Join(", ", hidden.Order()));

        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var number = workspace.CreateNode(GraphNodeKind.Int32, x: 100, y: 100);
        var catalog = NodeCatalogViewModel.BuildEntries(workspace, null, null).Select(entry => entry.KindName).ToHashSet();
        Require(!catalog.Overlaps(hidden) && catalog.Contains("BreakVector3") && catalog.Contains("ToMatrix3x3"),
            "The node list must offer Break and the matrix nodes, but no automatic conversion.");

        var view = new GraphEditorView { DataContext = workspace };
        var window = new Window { Content = view, Width = 900, Height = 650 };
        window.Show();
        try
        {
            var entries = typeof(GraphEditorView).GetMethod("BuildNodeSearchEntries", BindingFlags.Instance | BindingFlags.NonPublic)!;
            HashSet<string> Search() => ((NodeCatalogEntryViewModel[])entries.Invoke(view, null)!).Select(entry => entry.KindName).ToHashSet();
            Require(!Search().Overlaps(hidden), "The node search must not offer an automatic conversion.");
            var pending = typeof(GraphEditorView).GetField("_pendingSearchConnection", BindingFlags.Instance | BindingFlags.NonPublic)!;
            pending.SetValue(view, Activator.CreateInstance(Nullable.GetUnderlyingType(pending.FieldType) ?? pending.FieldType, number, null));
            Require(Search().Contains("Int32ToFloat"), "The search at the loose end of a wire must offer the conversions of its type.");
            Require(!Search().Overlaps(attributes), "The search at the loose end of a wire offers no card for one attribute.");
            pending.SetValue(view, null);
        }
        finally { window.Close(); }
    }

    private static void VerifyInteractiveAutoConversion()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        var vec2 = workspace.CreateNode(GraphNodeKind.FloatX2, x: 100, y: 120);
        var vec3 = workspace.CreateNode(GraphNodeKind.Vector3ToVector4, x: 500, y: 120);
        Require(!workspace.CanConnectNodes(vec2, vec3, out _, targetPortId: "a"),
            "Strict direct connection checks must still reject mismatched types.");
        Require(workspace.CanConnectNodes(vec2, vec3, out _, targetPortId: "a", allowAutoConversion: true),
            "Interactive connection checks must allow unique explicit conversions.");

        workspace.BeginConnection(vec2);
        workspace.CompleteConnection(vec3, "a");
        var inserted = workspace.Nodes.SingleOrDefault(node => node.Definition.Kind == GraphNodeKind.Vector2ToVector3);
        Require(inserted is not null &&
                workspace.Connections.Any(edge => edge.Source == vec2 && edge.Target == inserted && edge.TargetPortId == "a") &&
                workspace.Connections.Any(edge => edge.Source == inserted && edge.Target == vec3 && edge.TargetPortId == "a") &&
                workspace.TypeProblems.Count == 0,
            "CompleteConnection must auto-insert a unique Vector2ToVector3 conversion node between FloatX2 and FloatX3.");
        Require(workspace.History.Undo() &&
                !workspace.Nodes.Contains(inserted!) &&
                workspace.Connections.Count == 0,
            "Undoing an auto-converted connection must remove both edges and the inserted converter node.");
        Require(workspace.History.Redo() &&
                workspace.Nodes.Any(node => node.Id == inserted!.Id) &&
                workspace.Connections.Count == 2,
            "Redoing an auto-converted connection must restore the converter node and both edges.");

        var breakTarget = workspace.CreateNode(new GraphNodeKind("FloatToInt32"), x: 700, y: 260);
        var vec3Source = workspace.CreateNode(GraphNodeKind.FloatX3, x: 100, y: 260);
        var beforeNodes = workspace.Nodes.Count;
        var beforeConnections = workspace.Connections.Count;
        workspace.BeginConnection(vec3Source);
        workspace.CompleteConnection(breakTarget, "a");
        Require(workspace.Nodes.Count == beforeNodes && workspace.Connections.Count == beforeConnections,
            "Ambiguous conversions (e.g. FloatX3 -> Float) must not auto-insert a node.");

        var addNode = workspace.CreateNode(new GraphNodeKind("Add"), x: 900, y: 120);
        var aItem = addNode.VisibleInputPortItems.Single(item => item.Port.Id == "a");
        Require(aItem.Parameter is { HasConnection: false, CanEditValue: true },
            "Unconnected input pins with matching parameters must expose an editable inline parameter.");
        var scalar = workspace.CreateNode(GraphNodeKind.Float, x: 700, y: 120);
        Require(workspace.TryConnectNodes(scalar, addNode, out _, targetPortId: "a"),
            "Connecting scalar to Add.a must succeed.");
        Require(aItem.Parameter!.HasConnection && !aItem.Parameter.CanEditValue,
            "Connecting an input pin must immediately update Parameter.HasConnection/CanEditValue.");
        Require(workspace.History.Undo() && !aItem.Parameter.HasConnection && aItem.Parameter.CanEditValue,
            "Undoing a connection must immediately restore Parameter.HasConnection=false.");
    }

    private static void VerifyExternalDefinitions()
    {
        var root = Path.Combine(AppDataDirectory.Root, "conversion-registry-tests", Guid.NewGuid().ToString("N"));
        var firstDirectory = Path.Combine(root, "first");
        var secondDirectory = Path.Combine(root, "second");
        var invalidDirectory = Path.Combine(root, "invalid");
        Directory.CreateDirectory(firstDirectory);
        Directory.CreateDirectory(secondDirectory);
        Directory.CreateDirectory(invalidDirectory);
        File.WriteAllText(Path.Combine(firstDirectory, "conversion.json"), ExternalDefinition().ToJsonString());
        File.WriteAllText(Path.Combine(secondDirectory, "conversion.json"), ExternalDefinition().ToJsonString());
        var first = GraphNodeDefinition.LoadDirectory(firstDirectory, out var warnings).Single();
        Require(warnings.Count == 0, "A valid external conversion declaration must load.");
        var second = GraphNodeDefinition.LoadDirectory(secondDirectory, out warnings).Single();
        Require(warnings.Count == 0, "Alternative explicit converters must be permitted.");
        Require(new GraphConversionRegistry([first]).Resolve("Float", "FloatX2").Status ==
                GraphConversionStatus.Unique &&
                new GraphConversionRegistry([first, second]).Resolve("Float", "FloatX2").Status ==
                GraphConversionStatus.Ambiguous,
            "Registry resolution must diagnose alternatives instead of choosing one silently.");

        var scalar = Snapshot(GraphNodeDefinition.Core.Single(node => node.Kind == GraphNodeKind.Float));
        var conversion = Snapshot(first);
        var program = VfxProgram.Compile(new([scalar, conversion], [new(scalar.Id, conversion.Id, "a")]));
        var instruction = program.CustomInstructions.Single(item => item.NodeId == conversion.Id);
        Require(instruction.TypeId == first.TypeId && instruction.OutputWidth == 2 &&
                instruction.Inputs.Single().SourceWidth == 1,
            "External conversions must compile through their actual custom runtime ABI, not a width cast.");

        var profiles = new TeamProfilesService(Path.Combine(root, "profiles.json"));
        Require(profiles.Save(null, "Conversion A", "", firstDirectory), profiles.Status);
        var firstProfile = profiles.Active.Id;
        using var catalog = new NodeDefinitionCatalog(profiles);
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager(), nodeDefinitions: catalog);
        var source = Snapshot(GraphNodeDefinition.Core.Single(node => node.Kind == GraphNodeKind.Float));
        var target = Snapshot(GraphNodeDefinition.Core.Single(node => node.Kind == GraphNodeKind.AddVector2));
        workspace.InitializeFromSnapshot(new([source, target], [new(source.Id, target.Id, "a")]));
        var original = workspace.CreateSnapshot();
        Require(workspace.TypeProblems.Single().Message.Contains(first.QualifiedName) &&
                !workspace.TypeProblems.Single().Message.Contains(second.QualifiedName),
            "Suggestions must use active project definitions, not the retained global registry.");
        Require(profiles.Save(null, "Conversion B", "", secondDirectory), profiles.Status);
        Require(workspace.TypeProblems.Single().Message.Contains(second.QualifiedName) &&
                !workspace.TypeProblems.Single().Message.Contains(first.QualifiedName) &&
                GraphSnapshot.ContentEquals(original, workspace.CreateSnapshot()),
            "Project switching must refresh conversion diagnostics without editing the graph.");
        profiles.Select(firstProfile);

        foreach (var mutate in new Action<JsonObject>[]
        {
            node => node["conversions"]![0]!["mode"] = "implicit",
            node => node["conversions"]![0]!["inputPortId"] = "missing",
            node => node["conversions"]![0]!["outputPortId"] = "missing",
            node => node["conversions"]![0]!["outputPortId"] = null,
            node => ((JsonArray)node["conversions"]!).Add(node["conversions"]![0]!.DeepClone()),
            node => node["outputPorts"]![0]!["portType"] = "Float"
        })
        {
            var invalid = ExternalDefinition();
            mutate(invalid);
            File.WriteAllText(Path.Combine(invalidDirectory, "invalid.json"), invalid.ToJsonString());
            Require(GraphNodeDefinition.LoadDirectory(invalidDirectory, out warnings).Count == 0 &&
                    warnings.Any(message => message.Contains("conversion", StringComparison.OrdinalIgnoreCase)),
                "Invalid, duplicate, implicit and identity conversion declarations must be rejected.");
        }
    }

    private static JsonObject ExternalDefinition() => new()
    {
        ["schemaVersion"] = 1, ["typeId"] = Guid.NewGuid().ToString("D"),
        ["namespace"] = "ConversionTests", ["kind"] = "Convert_" + Guid.NewGuid().ToString("N"),
        ["name"] = "Explicit fixture conversion", ["group"] = "Conversions",
        ["portType"] = "FloatX2", ["portCategory"] = "Parameter",
        ["inputPorts"] = new JsonArray(new JsonObject
        { ["id"] = "a", ["name"] = "Value", ["portType"] = "Float" }),
        ["outputPorts"] = new JsonArray(new JsonObject
        { ["id"] = "value", ["name"] = "Value", ["portType"] = "FloatX2" }),
        ["runtime"] = new JsonObject
        { ["kind"] = "custom", ["abiVersion"] = 1, ["execution"] = "parameter" },
        ["conversions"] = new JsonArray(new JsonObject
        { ["inputPortId"] = "a", ["outputPortId"] = "value", ["mode"] = "explicit" })
    };

    private static GraphNodeSnapshot Snapshot(GraphNodeDefinition node) =>
        new(Guid.NewGuid(), node.Kind, node.Name, 0, 0, node.PortType, node.PortCategory);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
