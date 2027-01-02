using System.Text.Json;
using System.Runtime.InteropServices;
using Avalonia.Controls;
using Avalonia.Threading;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Mcp;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;
using LiberaFx.Views.Panels;

// #416 (docs/design/game-seed.md): Use Seed as document content, in the package, in the properties and over MCP, and how the
// seed of a play reaches the effects inside.
internal static class SeedTests
{
    private const uint Seeds = 32, Shared = 32768, TrulyRandom = 65536, TakesShared = 131072, TakesTrulyRandom = 1048576;

    public static void Run()
    {
        Document();
        Package();
        Children();
        Properties();
        SystemSeedTests.Run();
        RandomSeedTests.Run();
        Console.WriteLine("Use Seed passed.");
    }

    private static void Document()
    {
        Require(SeedSetting.Saved(null) is null && SeedSetting.Saved(new(SeedSource.Fixed)) is null, "Use Seed with 0 is the first state: nothing is saved.");
        Require(SeedSetting.Saved(new(SeedSource.Shared, 7)) == new SeedSetting(SeedSource.Shared), "A source without a number keeps none.");
        var graph = BundledSamples.Open("CpuFountain");
        Require(graph.Seed is null, "A sample has the first state.");
        foreach (var seed in new SeedSetting[] { new(SeedSource.Fixed, 9), new(SeedSource.Shared), new(SeedSource.TrulyRandom) })
        {
            var changed = graph with { Seed = seed };
            Require(!GraphSnapshot.ContentEquals(graph, changed) && !GraphSnapshot.EquivalentIgnoringIds(graph, changed), $"{seed} is document content.");
            var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
            workspace.InitializeFromSnapshot(changed);
            using var file = new MemoryStream();
            new ProjectFileService().SaveAsync(file, workspace).GetAwaiter().GetResult();
            file.Position = 0;
            Require(ProjectDocumentReader.LoadAsync(file).GetAwaiter().GetResult().Graph.Seed == seed, $"{seed} comes back from the file.");
        }
    }

    private static void Package()
    {
        var graph = Parent(null);
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        var read = Marshal.GetDelegateForFunctionPointer<SeedSourceOf>(NativeLibrary.GetExport(library, "libera_package_seed_source"));
        foreach (var (root, child, flags, source, takes) in new (SeedSetting?, PackageGroupSeed?, uint, uint, byte)[]
        {
            (null, null, 0, 0, 0), (new(SeedSource.Fixed), null, 0, 0, 0), (new(SeedSource.Fixed, 9), null, Seeds, 0, 0),
            (null, new(SystemSeedSource.Fixed), Seeds, 0, 0), (null, new(SystemSeedSource.Effect), 0, 0, 0), (null, new(SystemSeedSource.TrulyRandom), Seeds | TakesTrulyRandom, 0, 0), (new(SeedSource.Shared), null, Shared | TakesShared, 1, 1),
            (new(SeedSource.TrulyRandom), new(SystemSeedSource.Fixed, 3), Seeds | TrulyRandom, 2, 0)
        })
        {
            var package = SpawnableGroupPackage.Compile(Child(graph with { Seed = root }, child));
            var bytes = SpawnableGroupPackageBinary.Serialize(package);
            Require((BitConverter.ToUInt32(bytes, 20) & (Seeds | Shared | TrulyRandom | TakesShared | TakesTrulyRandom)) == flags, $"{root}, {child}: header flags 0x{BitConverter.ToUInt32(bytes, 20):X}.");
            Require(read(bytes, 24, out var from, out var takesShared, out var takesTrulyRandom) == 0 && takesTrulyRandom == (source == 2 || (flags & TakesTrulyRandom) != 0 ? 1 : 0) && from == source && takesShared == takes, $"{root}, {child}: the first 24 bytes say {from}, {takesShared}.");
            var back = SpawnableGroupPackageBinary.Deserialize(bytes);
            Require(back.Seed == package.Seed && back.SeedSource == package.SeedSource && back.TakesSharedSeed == package.TakesSharedSeed &&
                back.Templates.Select(template => template.Seed).SequenceEqual(package.Templates.Select(template => template.Seed)), $"{root}, {child}: read back.");
        }
        // Flags that contradict each other: refused here and by Core.
        foreach (var wrong in new[] { Shared, Shared | TrulyRandom | TakesShared })
        {
            var bytes = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(graph));
            BitConverter.GetBytes(BitConverter.ToUInt32(bytes, 20) | wrong).CopyTo(bytes, 20);
            Require(Refused(() => SpawnableGroupPackageBinary.Deserialize(bytes)) && read(bytes, (ulong)bytes.Length, out _, out _, out _) != 0, $"Header flags {wrong} are refused.");
        }
        Require(Refused(() => SpawnableGroupPackage.Compile(Child(graph, new(SystemSeedSource.Shared)))), "Shared is a choice of Random nodes, not of a group.");
        Require(Refused(() => SpawnableGroupPackage.Compile(Child(graph, new(SystemSeedSource.Fixed), 1.5))), "The seed of a group is a whole number.");
        // A truly random group without the flag that says so. `read` looks at the header alone; that Core refuses the package is in SpawnablePackageVersionTests.
        var lost = SpawnableGroupPackageBinary.Serialize(SpawnableGroupPackage.Compile(Child(graph, new(SystemSeedSource.TrulyRandom))));
        BitConverter.GetBytes(BitConverter.ToUInt32(lost, 20) & ~TakesTrulyRandom).CopyTo(lost, 20);
        Require(Refused(() => SpawnableGroupPackageBinary.Deserialize(lost)), "A truly random group needs the header flag.");
    }

    // An effect inside has numbers of its own that change with the play's seed, unless one is typed for it.
    private static void Children()
    {
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        var graph = Parent(null); // one for all: the numbers of an instance also come from the id of its node
        string Play(uint root, PackageGroupSeed? child) => string.Join(" ", EffectNodePlayTests.Points(Child(graph with { Seed = new(SeedSource.Fixed, root) }, child),
            EffectNodePlayTests.Translation([0, 0, 0]), library).SelectMany(step => step).Select(point => FormattableString.Invariant($"{point[0]:R},{point[1]:R},{point[2]:R}")));
        var zero = Play(0, null);
        var five = Play(5, null);
        Require(zero.Length != 0 && zero != five, "Another seed of the play gives the effect inside other numbers.");
        Require(Play(5, null) == five, "The same seed repeats them.");
        var three = Play(0, new(SystemSeedSource.Fixed, 3));
        Require(three != zero && three == Play(5, new(SystemSeedSource.Fixed, 3)), "A number typed for the effect inside holds, whatever the play's.");
    }

    private static void Properties()
    {
        var graph = new GraphWorkspaceViewModel(new UndoRedoManager());
        var provider = new ActiveGraphProvider(graph);
        var pane = new NodePropertiesPaneViewModel(provider);
        var view = new NodePropertiesView { DataContext = pane };
        var window = new Window { Width = 420, Height = 900, Content = view };
        window.Show();
        try
        {
            Dispatcher.UIThread.RunJobs();
            var use = view.FindControl<CheckBox>("RootUseSeedBox")!;
            var number = view.FindControl<TextBox>("RootSeedNumberBox")!;
            var from = view.FindControl<ComboBox>("RootSeedSourceBox")!;
            Require(use.IsChecked == true && number.IsEffectivelyVisible && number.Text == "0" && !from.IsEffectivelyVisible, "A new effect: Use Seed on, 0.");
            pane.RootSeedNumber = "12";
            pane.RootSeedNumber = "-1";
            Require(graph.Seed == new SeedSetting(SeedSource.Fixed, 12) && number.Text == "12", "A wrong number changes nothing.");
            use.IsChecked = false;
            Dispatcher.UIThread.RunJobs();
            Require(graph.Seed.Source == SeedSource.Shared && !number.IsEffectivelyVisible && from.IsEffectivelyVisible && from.SelectedIndex == 0 && from.ItemCount == 2, "Off: Shared first.");
            from.SelectedIndex = 1;
            Dispatcher.UIThread.RunJobs();
            Require(graph.Seed.Source == SeedSource.TrulyRandom, "Truly Random is the second.");
            Require(graph.History.Undo() && graph.History.Undo() && graph.Seed.Number == 12, "Every choice is one undo step.");
            Dispatcher.UIThread.RunJobs();
            Require(use.IsChecked == true && number.Text == "12", "The properties follow undo.");
            SystemProperties(graph, pane, view);
        }
        finally { window.Close(); }
        Require(Ask(null, null) == """{"from":"fixed","seed":12}""" && Ask("shared", null) == """{"from":"shared","seed":0}""" &&
            Ask("trulyRandom", null) == """{"from":"trulyRandom","seed":0}""" && Ask(null, 4) == """{"from":"fixed","seed":4}""", "libera_seed reads and sets.");
        Require(Refuses("shared", 4) && Refuses("1", null) && graph.Seed.Number == 4, "libera_seed refuses a number for another source and an unknown source.");

        string Ask(string? source, uint? seed)
        {
            var task = SeedMcpTools.Seed(provider, source, seed);
            while (!task.IsCompleted) Dispatcher.UIThread.RunJobs();
            return task.GetAwaiter().GetResult();
        }
        bool Refuses(string source, uint? seed)
        {
            try { Ask(source, seed); return false; }
            catch (ModelContextProtocol.McpException) { return true; }
        }
    }

    // A Particle card on the GPU shows the same settings as one on the CPU.
    private static void SystemProperties(GraphWorkspaceViewModel graph, NodePropertiesPaneViewModel pane, NodePropertiesView view)
    {
        var before = graph.CreateSnapshot();
        var node = graph.CreateNode(new GraphNodeKind("CpuParticle"));
        graph.SetParameter(node, RunsOnSetting.ParameterId, JsonSerializer.SerializeToElement(RunsOnSetting.Gpu));
        graph.SelectNode(graph.GetNode(node.Id));
        Dispatcher.UIThread.RunJobs();
        var shown = pane.Parameters.Select(parameter => parameter.Id).ToArray();
        Require(new[] { SystemSeedSetting.ParameterId, BirthSpreadSetting.ParameterId, ParticleStaySetting.ParameterId, ParticleStaySetting.StopsAtId }.All(shown.Contains) &&
            !view.FindControl<TextBlock>("SeedNoteText")!.IsEffectivelyVisible, "A Particle on the GPU shows Random from, Spread births and When life ends: " + string.Join(", ", shown));
        Require(graph.History.Undo() && graph.History.Undo() && graph.Nodes.Count == before.Nodes.Count, "The test leaves the effect as it was.");
    }

    /// <summary>The fountain in an Effect node; the node has no number of its own.</summary>
    private static GraphSnapshot Parent(SeedSetting? seed)
    {
        var graph = EffectNodePlayTests.Parent(new EffectNodeAssets.LoadedEffect(Path.GetFullPath("fountain.lfxproj"), BundledSamples.Open("CpuFountain") with { WarmupTime = 0 }, "1", []));
        // The plays there have one seed for all; here each has the first state.
        return graph with { Seed = seed, Nodes = [.. graph.Nodes.Select(node => node.Kind != GraphNodeKind.SpawnableGroup ? node : node with
        {
            ChildGraph = node.ChildGraph! with { Seed = null }, Parameters = [.. (node.Parameters ?? []).Where(item => item.Id is not (SystemSeedSetting.ParameterId or "seed"))]
        })] };
    }

    private static GraphSnapshot Child(GraphSnapshot graph, PackageGroupSeed? seed, double? number = null) => seed is null ? graph : graph with
    {
        Nodes = [.. graph.Nodes.Select(node => node.Kind != GraphNodeKind.SpawnableGroup ? node : node with
        {
            Parameters = [.. node.Parameters ?? [], new(SystemSeedSetting.ParameterId, SystemSeedSetting.ParameterType, JsonSerializer.SerializeToElement((int)seed.Source)),
                new("seed", "float", JsonSerializer.SerializeToElement(number ?? seed.Number))]
        })]
    };

    private static bool Refused(Action action)
    {
        try { action(); return false; }
        catch (InvalidDataException) { return true; }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)] private delegate int SeedSourceOf(byte[] package, ulong bytes, out uint source, out byte takesShared, out byte takesTrulyRandom);
}
