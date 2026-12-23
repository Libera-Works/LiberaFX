using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.Tests;

// #420 several renderers in one CPU Particle or Direct Draw: a draw's nodeId is its renderer's card, its systemNodeId the
// particle system. Core reads the package; copies of a system, of a group and of a placed effect have cards of their own.
internal static class ManyRenderersTests
{
    public static void Run()
    {
        var folder = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_DATA_ROOT")!, "many-renderers-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(folder);
        try
        {
            Package();
            SharedCard();
            Placed(folder);
            Editing();
        }
        finally { Directory.Delete(folder, true); }
        Console.WriteLine("PASS Several renderers in one system: every kind, CPU and Direct; copies have cards of their own");
    }

    private static void Package()
    {
        var graph = ManyRenderersFixture.AllKinds();
        GraphValidator.ValidateDocument(graph);
        var package = SpawnableGroupPackage.Compile(graph);
        var draws = Draws(package.RootRenderConfiguration);
        Require(draws.Length == 20 && draws.Select(draw => draw.Card).Distinct().Count() == 20, $"Twenty draws have ids of their own: {draws.Length}.");
        foreach (var system in graph.Nodes.Where(node => node.ChildGraph is not null && node.Name.StartsWith("CPU ", StringComparison.Ordinal) ||
                     node.Name.StartsWith("Direct ", StringComparison.Ordinal)))
        {
            var cards = system.ChildGraph!.Nodes.Where(node => CpuParticleSchema.IsRenderer(node.Kind)).Select(node => node.Id).ToArray();
            Require(cards.Length == 2 && draws.Where(draw => draw.System == system.Id).Select(draw => draw.Card).SequenceEqual(cards),
                $"{system.Name}: both renderers draw this system's particles under their own ids, in their order.");
        }
        CoreReads(package);
        CoreReads(SpawnableGroupPackage.Compile(ManyRenderersFixture.Picture()));
    }

    // Two systems with the same card can only come from outside the editor.
    private static void SharedCard()
    {
        var card = ManyRenderersFixture.NewCard(ManyRenderersFixture.Kinds[0]);
        var graph = new GraphSnapshot([ManyRenderersFixture.Particles("One", 0, card), ManyRenderersFixture.Particles("Other", 0, card)], []);
        try { CpuParticleCompilation.Draws(graph, null); }
        catch (InvalidDataException error) when (error.Message.Contains("'One'", StringComparison.Ordinal) && error.Message.Contains("'Other'", StringComparison.Ordinal))
        {
            return;
        }
        throw new InvalidOperationException("Two systems with the same renderer card must be refused by name.");
    }

    // A library group, a Spawnable Group and a placed effect, each used twice in one effect.
    private static void Placed(string folder)
    {
        var library = new GroupAssetLibrary(Path.Combine(folder, "groups"));
        var asset = library.Create("Two sprites", ManyRenderersFixture.Picture());
        foreach (var kind in new[] { GraphNodeKind.GraphGroup, GraphNodeKind.SpawnableGroup })
        {
            var definition = GraphNodeDefinition.Core.Single(item => item.Kind == kind);
            GraphNodeSnapshot Use(string name)
            {
                var id = Guid.NewGuid();
                return new(id, definition.Kind, name, 0, 0, definition.PortType, definition.PortCategory,
                    ChildGraph: GroupCompilationResolver.Clone(asset.Graph, id, out _), GroupAsset: new(asset.Id, asset.Revision, false));
            }
            var resolved = new GroupCompilationResolver([library]).Resolve(new GraphSnapshot([Use("A"), Use("B")], []));
            TwoCopies(SpawnableGroupPackage.Compile(resolved), $"A {kind.Value} used twice");
        }

        var file = Path.Combine(folder, "child.lfxproj");
        var effect = new EffectNodeAssets.LoadedEffect(file, ManyRenderersFixture.Picture(), "1", []);
        GraphNodeSnapshot Place() => EffectNodeAssets.CreateNode(effect, null, null, 0, 0);
        var start = FinishFixtures.Node("OnStart");
        var both = FinishFixtures.Node("Sequence");
        var (first, second) = (Place(), Place());
        TwoCopies(SpawnableGroupPackage.Compile(new GraphSnapshot([start, both, first, second],
        [
            new(start.Id, both.Id, "signal", "then"), new(both.Id, first.Id, "spawn", "then_0"), new(both.Id, second.Id, "spawn", "then_1")
        ])), "An effect placed twice");
    }

    // Every render configuration of the package is read by Core; two uses of the picture have eight draws, unless both share one
    // body (then one configuration serves both).
    private static void TwoCopies(SpawnableGroupPackage package, string label)
    {
        var scopes = package.Templates.Select(template => template.RenderConfiguration).Prepend(package.RootRenderConfiguration)
            .Select(Draws).Where(draws => draws.Length != 0).ToArray();
        Require(scopes.Length != 0 && scopes.All(draws => draws.Select(draw => draw.Card).Distinct().Count() == draws.Length && draws.Length is 4 or 8),
            $"{label}: every draw of a scope has its own id ({string.Join(", ", scopes.Select(draws => draws.Length))} draws).");
        CoreReads(package);
    }

    private static void Editing()
    {
        var workspace = new GraphWorkspaceViewModel(new UndoRedoManager());
        workspace.InitializeFromSnapshot(ManyRenderersFixture.Picture());
        workspace.SetSelection(workspace.Nodes.ToArray());
        var copied = workspace.CreateSelectionSnapshot();
        Require(copied.Nodes.Count == 3, $"The whole picture is copied: {copied.Nodes.Count} nodes.");
        var before = workspace.CreateSnapshot();
        workspace.PasteSnapshot(copied, 500, 500);
        HasDraws("Pasted once", 8);
        workspace.PasteSnapshot(copied, 1000, 500);
        HasDraws("Pasted twice", 12);
        Require(workspace.History.Undo() && workspace.History.Undo() && GraphSnapshot.ContentEquals(before, workspace.CreateSnapshot()), "Undo takes both copies away.");
        HasDraws("Undone", 4);
        Require(workspace.History.Redo() && workspace.History.Redo(), "Redo brings them back.");
        HasDraws("Redone", 12);
        workspace.PasteDocument(ManyRenderersFixture.Picture(), 0, 900);
        HasDraws("A document pasted beside them", 16);

        void HasDraws(string label, int expected)
        {
            var graph = workspace.CreateSnapshot();
            GraphValidator.ValidateDocument(graph);
            var draws = Draws(SpawnableGroupPackage.Compile(graph).RootRenderConfiguration);
            Require(draws.Length == expected && draws.Select(draw => draw.Card).Distinct().Count() == expected,
                $"{label}: {expected} draws with ids of their own, got {draws.Length}.");
        }
    }

    private static (Guid Card, Guid System)[] Draws(byte[] configuration)
    {
        if (configuration.Length == 0) return [];
        using var document = JsonDocument.Parse(configuration);
        return !document.RootElement.TryGetProperty("cpuParticles", out var draws) ? []
            : [.. draws.EnumerateArray().Select(draw => (draw.GetProperty("nodeId").GetGuid(), draw.GetProperty("systemNodeId").GetGuid()))];
    }

    // MaterialMergeReport describes every render configuration with Core and throws Core's own words.
    private static void CoreReads(SpawnableGroupPackage package) =>
        _ = MaterialMergeReport.Read(package, PreviewNativeLibrary.ResolveLibraryPath(), new Dictionary<Guid, string>());

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
