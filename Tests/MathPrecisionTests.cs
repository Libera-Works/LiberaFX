using System.Runtime.InteropServices;
using System.Text.Json;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using LiberaFx.Views.Windows;

namespace LiberaFx.Tests;

// #361: Sin, Cos, Tan, ATan2, Pow, Exp and Log are one node each. The project chooses the fast or the exact formula, a node can
// say otherwise, and the converter puts the result into the package.
internal static class MathPrecisionTests
{
    private static readonly string[] Names = ["Sin", "Cos", "Tan", "ATan2", "Pow", "Exp", "Log"];

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphCreate(byte[] data, ulong count, out IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate void GraphDestroy(IntPtr graph);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int GraphEvaluate(IntPtr graph, byte[] particles, ulong count, IntPtr custom, ulong customStride, double[] values);

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException("Math precision: " + message);
    }

    public static void Run()
    {
        var root = Path.Combine(AppDataDirectory.Root, "math-precision-tests");
        if (Directory.Exists(root)) Directory.Delete(root, true);
        Directory.CreateDirectory(root);
        try
        {
            OneNodeEach();
            ProjectAndNode();
            InsideGroups();
            AfterSignal();
            Values();
            SettingsFile(root);
            CommandLine(root);
            Editor(root);
        }
        finally
        {
            MathPrecision.Current = MathPrecision.Fast;
            if (Directory.Exists(root)) Directory.Delete(root, true);
        }
        Console.WriteLine("Math precision tests passed.");
    }

    private static void OneNodeEach()
    {
        var offered = GraphNodeDefinition.AuthoringCore.Select(item => item.TypeName).ToHashSet(StringComparer.OrdinalIgnoreCase);
        foreach (var name in Names)
        {
            Require(offered.Contains(name) && !offered.Contains("F" + name) && !offered.Contains(MathPrecision.FastPrefix + name), $"{name} is not one node.");
            Require(GraphNodeDefinition.Find(new("F" + name)) is null, $"F{name} is still a node.");
            var (exact, fast) = (Definition(name), Definition(MathPrecision.FastPrefix + name));
            Require(fast.IsInternalRuntime && Ports(exact) == Ports(fast), $"the two formulas of {name} do not take the same inputs: {Ports(exact)} and {Ports(fast)}.");
            Require(exact.Parameters.Single(item => item.Id == MathPrecision.ParameterId).Advanced, $"the precision of {name} is not among the advanced settings.");
        }

        static string Ports(GraphNodeDefinition node) => string.Join(", ", node.InputPorts!.Select(port =>
            $"{port.Id} = {node.Parameters.Single(item => item.Id == port.Id).DefaultValue.GetDouble()}"));
    }

    /// <summary>The type ids of the maths instructions of an effect with every one of the nodes.</summary>
    private static Guid[] Compiled(string project, string own)
    {
        MathPrecision.Current = project;
        try
        {
            var nodes = Names.Select(name => Node(name, own)).ToArray();
            return [.. VfxProgram.Compile(new(nodes, [])).CustomInstructions.Select(item => item.TypeId)];
        }
        finally { MathPrecision.Current = MathPrecision.Fast; }
    }

    private static void ProjectAndNode()
    {
        Require(MathPrecision.Current == MathPrecision.Fast && ProjectSettings.Empty.EffectiveMathPrecision == MathPrecision.Fast, "a project starts with the fast formulas.");
        Guid[] exact = [.. Names.Select(name => Definition(name).TypeId)], fast = [.. Names.Select(name => Definition(MathPrecision.FastPrefix + name).TypeId)];
        foreach (var (project, own, expected) in new[]
        {
            ("fast", "", fast), ("exact", "", exact), ("fast", "exact", exact), ("exact", "fast", fast), ("fast", "fast", fast), ("exact", "exact", exact)
        })
            Require(Compiled(project, own).SequenceEqual(expected), $"project {project}, node \"{own}\": the wrong formulas.");
        var refused = "";
        try { Compiled("fast", "rough"); }
        catch (InvalidDataException ex) { refused = ex.Message; }
        Require(refused.Contains("rough", StringComparison.Ordinal), "a precision that does not exist must be refused: " + refused);
    }

    // A group can show the precision of a node inside it, and each use then has its own.
    private static void InsideGroups()
    {
        var sine = Node("Sin", "");
        var item = new GroupExposedItem(Guid.NewGuid(), "Precision", "", "", 0, "parameter", [new(sine.Id, MathPrecision.ParameterId)]);
        GraphNodeSnapshot Use(string own) => new(Guid.NewGuid(), GraphNodeKind.GraphGroup, "Use", 0, 0, "Float", GraphPortCategory.Parameter,
            ChildGraph: new([sine], [], [item]))
        { GroupOverrides = [new(item.Id, [new(JsonSerializer.SerializeToElement(own))])] };
        var lowered = MathPrecision.Lower(new([Use("exact"), Use("fast"), Use("")], []));
        Require(lowered.Nodes.Select(node => node.ChildGraph!.Nodes.Single().Kind.Value).SequenceEqual(["Sin", "MathRuntimeFastSin", "MathRuntimeFastSin"]),
            "the values of a group's uses are lost: " + string.Join(", ", lowered.Nodes.Select(node => node.ChildGraph!.Nodes.Single().Kind.Value)));
    }

    // A value that a Signal of the same frame changes goes through every arithmetic node, whichever formula it takes.
    private static void AfterSignal()
    {
        var arithmetic = GraphNodeDefinition.All.Where(item => item.TypeId.ToString("D").StartsWith("74305ac1-91b2-4c33-8d44-", StringComparison.Ordinal) &&
            item.Runtime is not null && item.GetInputPortType("a") == "Float").ToArray();
        Require(arithmetic.Length > 20, $"only {arithmetic.Length} arithmetic nodes.");
        foreach (var definition in arithmetic)
        {
            var (count, node) = (Node("SignalToNumber"), Node(definition.TypeName));
            _ = VfxProgram.Compile(new([count, node], [new(count.Id, node.Id, "a", "value")]));
        }
    }

    // Both formulas give the same function of the same inputs: ATan2 takes Y first in both.
    private static void Values()
    {
        var library = NativeLibrary.Load(Environment.GetEnvironmentVariable("LIBERAFX_NATIVE_TEST_LIBRARY") is { Length: > 0 } path
            ? path : PreviewNativeLibrary.ResolveLibraryPath());
        try
        {
            T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
            var (create, destroy, evaluate) = (Export<GraphCreate>("libera_render_graph_create"), Export<GraphDestroy>("libera_render_graph_destroy"),
                Export<GraphEvaluate>("libera_render_graph_evaluate"));
            double Value(string name, string own, double a, double b)
            {
                var compiled = RenderGraphCompilation.Compile(MathPrecision.Lower(new([Renderer("CpuParticleModelDraw", Node(name, own, a, b))], [])).Nodes.Single());
                Require(create(compiled.Binary, (ulong)compiled.Binary.Length, out var graph) == 0, name + " must load.");
                try
                {
                    var values = new double[compiled.Stride];
                    var particle = new byte[160];
                    BitConverter.TryWriteBytes(particle.AsSpan(104), 1.0); // life
                    Require(evaluate(graph, particle, 1, IntPtr.Zero, 0, values) == 0, name + " must run.");
                    return values[compiled.Outputs.Single(item => item.Id == "scale").Offset];
                }
                finally { destroy(graph); }
            }
            foreach (var (name, a, b, expected) in new[]
            {
                ("Sin", 2.0, 0.0, Math.Sin(2)), ("Cos", 2, 0, Math.Cos(2)), ("Tan", 1, 0, Math.Tan(1)), ("Exp", 1.5, 0, Math.Exp(1.5)), ("Log", 7, 0, Math.Log(7)),
                ("Pow", 3, 2.5, Math.Pow(3, 2.5)), ("Pow", 2.5, 3, Math.Pow(2.5, 3)),
                ("ATan2", 1, 0, Math.PI / 2), ("ATan2", 0, 1, 0), ("ATan2", 1, 3, Math.Atan2(1, 3)), ("ATan2", 3, 1, Math.Atan2(3, 1)), ("ATan2", 1, -3, Math.Atan2(1, -3))
            })
                foreach (var own in new[] { "exact", "fast" })
                {
                    var value = Value(name, own, a, b);
                    Require(Math.Abs(value - expected) <= 3e-6 * Math.Max(1, Math.Abs(expected)), $"{own} {name}({a}, {b}) is {value}, not {expected}.");
                }
        }
        finally { NativeLibrary.Free(library); }
        // The GPU Render Graph takes every one of them, with either formula (ATan2 has one there).
        foreach (var name in Names)
            foreach (var own in new[] { "exact", "fast" })
            {
                var renderer = MathPrecision.Lower(new([Renderer("GpuParticleModelRenderer", Node(name, own, 0.5, 0.5))], [])).Nodes.Single();
                Require(GpuRenderGraph.Compile(renderer, new GpuEditorState()).Base64.Length > 0, $"{own} {name} on the GPU");
            }
    }

    private static void SettingsFile(string root)
    {
        var path = Path.Combine(root, "exact.lfxsettings");
        ProjectSettingsFile.Save(path, ProjectSettings.Empty with { MathPrecision = "exact" });
        Require(ProjectSettingsFile.Load(path).EffectiveMathPrecision == "exact" && File.ReadAllText(path).Contains("\"mathPrecision\": \"exact\"", StringComparison.Ordinal), "the choice does not come back.");
        var plain = Path.Combine(root, "plain.lfxsettings");
        ProjectSettingsFile.Save(plain, ProjectSettings.Empty);
        Require(!File.ReadAllText(plain).Contains("mathPrecision", StringComparison.Ordinal), "a project that says nothing has no new field.");
        var bad = Path.Combine(root, "bad.lfxsettings");
        File.WriteAllText(bad, """{ "version": 1, "mathPrecision": "rough" }""");
        var told = "";
        try { ProjectSettingsFile.Load(bad); }
        catch (InvalidDataException ex) { told = ex.Message; }
        Require(told.Contains("mathPrecision", StringComparison.Ordinal), "another word must be refused: " + told);
    }

    private static void CommandLine(string root)
    {
        string Package(string name, string own, params string[] options)
        {
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(new([Node("Sin", own) with { Id = Guid.Parse("36100000-0000-4000-8000-000000000001") }], []));
            using var saved = new MemoryStream();
            new ProjectFileService().SaveAsync(saved, workspace).GetAwaiter().GetResult();
            var folder = Directory.CreateDirectory(Path.Combine(root, name)).FullName;
            var effect = Path.Combine(folder, "sine.lfxproj");
            File.WriteAllBytes(effect, saved.ToArray());
            var start = new System.Diagnostics.ProcessStartInfo(TestEnvironment.ConverterExecutable())
                { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
            foreach (var argument in (string[])["convert", effect, Path.Combine(folder, "sine.lfxp"), .. options]) start.ArgumentList.Add(argument);
            using var process = System.Diagnostics.Process.Start(start)!;
            var error = process.StandardError.ReadToEndAsync();
            _ = process.StandardOutput.ReadToEnd();
            process.WaitForExit();
            Require(process.ExitCode == 0, $"convert {name}: {error.Result}");
            // The type id of the instruction is in the package.
            var bytes = Directory.GetFiles(folder, "sine*.lfxp").Order(StringComparer.Ordinal).SelectMany(File.ReadAllBytes).ToArray();
            bool Has(string kind) => bytes.AsSpan().IndexOf(Definition(kind).TypeId.ToByteArray(bigEndian: true)) >= 0;
            return (Has("Sin"), Has("MathRuntimeFastSin")) switch { (true, false) => "exact", (false, true) => "fast", var other => other.ToString() };
        }
        string[] exact = ["--project", Path.Combine(root, "exact.lfxsettings")];
        Require(Package("none", "") == "fast", "the command line without a project does not use the fast formula.");
        Require(Package("project", "", exact) == "exact", "the command line does not follow the project.");
        Require(Package("node", "fast", exact) == "fast", "the command line does not follow the node.");
    }

    private static void Editor(string root)
    {
        var text = LocalizationService.Shared;
        var model = new MainViewModel();
        SettingsWindow? window = null;
        try
        {
            var profiles = model.TeamProfiles;
            Require(profiles.SetProjectSettingsFile(profiles.Active.Id, Path.Combine(root, "editor.lfxsettings")), profiles.Status);
            var workspace = model.Graph!;
            var sine = workspace.CreateNode(new("Sin"));
            string Applies(string place, string precision) => text.Get("ScalarMath.Precision." + place, text.Get("ScalarMath.Precision." + precision));
            Require(sine.AdvancedSummary == Applies("FromProject", "Fast"), "the card does not say which formula applies: " + sine.AdvancedSummary);

            window = new SettingsWindow { DataContext = model };
            window.SelectPage("ProjectsTab");
            window.Show();
            Dispatcher.UIThread.RunJobs();
            var box = window.FindControl<ComboBox>("ProjectMathBox")!;
            Require(box.SelectedIndex == 0, "the settings do not show Fast.");
            box.SelectedIndex = 1;
            Dispatcher.UIThread.RunJobs();
            Require(MathPrecision.Current == "exact" && ProjectSettingsFile.Load(Path.Combine(root, "editor.lfxsettings")).MathPrecision == "exact", "the settings page does not save the choice.");
            Require(sine.AdvancedSummary == Applies("FromProject", "Exact"), "the card does not follow the project: " + sine.AdvancedSummary);

            var editor = new NodeParameterEditorViewModel(workspace, sine, sine.Definition.Parameters.Single(item => item.Id == MathPrecision.ParameterId));
            Require(editor.StringChoices.Select(choice => choice.Name).SequenceEqual([text.Get("ScalarMath.Precision.ProjectIs", text.Get("ScalarMath.Precision.Exact")),
                text.Get("ScalarMath.Precision.Fast"), text.Get("ScalarMath.Precision.Exact")]), "the list of a node does not say what the project's choice is.");
            editor.StringChoice = "fast";
            Require(sine.AdvancedSummary == Applies("OnNode", "Fast"), "the card does not mark its own choice: " + sine.AdvancedSummary);

            static T Wait<T>(Task<T> task)
            {
                while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
                return task.GetAwaiter().GetResult();
            }
            string Call(string? precision = null) => JsonDocument.Parse(Wait(SharedPointMcpTools.SettingsFile(model, mathPrecision: precision))).RootElement.GetProperty("mathPrecision").GetString()!;
            Require(Call() == "exact" && Call("fast") == "fast" && MathPrecision.Current == "fast" && box.SelectedIndex == 0, "MCP does not read or change the project's choice.");
            try { Call("rough"); throw new InvalidOperationException("Math precision: MCP saved another word."); }
            catch (ModelContextProtocol.McpException) { }
        }
        finally
        {
            window?.Close();
            model.DisposeStorageFiles();
        }
    }

    private static GraphNodeSnapshot Renderer(string type, GraphNodeSnapshot math)
    {
        var definition = Definition(type);
        var graph = RenderGraphSchema.CreateDefault(definition.Kind);
        var result = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
        var widen = Node("ScalarToVector3");
        return new(Guid.NewGuid(), definition.Kind, type, 0, 0, definition.PortType, definition.PortCategory, ChildGraph: new([.. graph.Nodes, math, widen],
            [.. graph.Connections.Where(edge => edge.TargetNodeId != result.Id || edge.TargetPortId != "scale"), new(math.Id, widen.Id, "a", "value"), new(widen.Id, result.Id, "scale")]));
    }

    private static GraphNodeDefinition Definition(string name) => GraphNodeDefinition.All.Single(item => item.Namespace == "LiberaFx" && item.TypeName == name);

    private static GraphNodeSnapshot Node(string name, string own = "", double? a = null, double? b = null)
    {
        var definition = Definition(name);
        var parameters = new List<NodeParameterSnapshot>();
        if (own.Length > 0) parameters.Add(new(MathPrecision.ParameterId, "string", JsonSerializer.SerializeToElement(own)));
        foreach (var (id, value) in new[] { ("a", a), ("b", b) })
            if (value is { } number && definition.Parameters.Any(item => item.Id == id)) parameters.Add(new(id, "float", JsonSerializer.SerializeToElement(number)));
        return new(Guid.NewGuid(), definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory, Parameters: parameters);
    }
}
