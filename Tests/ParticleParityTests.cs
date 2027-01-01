using System.Text;
using System.Text.Json;
using LiberaFx.Converter.Cpu;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.Models.Commands;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Panels;

namespace LiberaFx.Tests;

/// <summary>
/// #562: CPU and GPU particles differ only in Signals. This finds from the definitions what only one of them has: the nodes of the stages
/// and of the Render Graphs, the operators of the kernels, the attributes, the renderer cards with their settings, the settings of the
/// particle card and the standard modules. Each one has a line in Tests/Fixtures/ParticleParity/particle-parity.json that says why, and a line that is no
/// longer needed fails too. The lists in docs/design/cpu-gpu-parity.md are written from it (--particle-parity write).
/// </summary>
internal static class ParticleParityTests
{
    private const string Begin = "<!-- particle-parity:begin -->", End = "<!-- particle-parity:end -->";

    /// <summary>What a line of the table says of a thing that one kind of particle has.</summary>
    private static readonly IReadOnlyDictionary<string, string> Verdicts = new Dictionary<string, string>
    {
        ["named"] = "The other side has it under another name or as a setting",
        ["gap"] = "Missing on the other side",
        ["signals"] = "Different on purpose: Signals",
        ["other"] = "Different for another reason"
    };

    /// <summary>What closes the gaps, in this order (#562). A finished item has no line left.</summary>
    private static readonly IReadOnlyDictionary<string, string> Items = new Dictionary<string, string>
    {
        ["1"] = "Nodes that only miss a row in the translation",
        ["2"] = "Quaternion and matrix nodes",
        ["3"] = "Inputs from the Effect Graph, ages and phase (#561)",
        ["4"] = "What a kernel has, in modules too",
        ["5"] = "Noise, random numbers and times in the Render Graph (#479)",
        ["6"] = "Ribbons",
        ["7"] = "Warm-up",
        ["8"] = "Light Renderer",
        ["9"] = "Random Int and Emit from Shape",
        ["later"] = "After the RC"
    };

    /// <param name="Id">area:name, for example "stage:CollidePlane".</param>
    /// <param name="Has">The side that has it.</param>
    private sealed record OneSided(string Id, string Has);
    private sealed record Line(string Id, string Has, string Verdict, string Why, string? Item = null);
    private sealed record Area(string Id, string Title, IReadOnlyList<string> Both, IReadOnlyList<OneSided> Single);

    public static void Run(bool write)
    {
        var areas = Areas();
        var root = GodotPackagePreviewTests.FindRepositoryRoot();
        var lines = JsonSerializer.Deserialize<Line[]>(File.ReadAllText(Path.Combine(root, "Tests", "Fixtures", "ParticleParity", "particle-parity.json")), JsonSerializerOptions.Web)!;
        var problems = Problems(areas, lines);
        if (problems.Count > 0)
            throw new InvalidOperationException("CPU and GPU particles differ only in Signals (#562). A new node, module or setting works on both, or " +
                "Tests/Fixtures/ParticleParity/particle-parity.json has a line that says why not:\n" + string.Join("\n", problems) +
                "\nAfter a change of that file, and after each \"The lists are old\", run the tests' program with --particle-parity write: it writes the lists in " +
                "docs/design/cpu-gpu-parity.md. Commit both files.");
        VerifyItFinds(areas, lines);
        VerifyModuleOnACard();
        var path = Path.Combine(root, "docs", "design", "cpu-gpu-parity.md");
        var page = File.ReadAllText(path).ReplaceLineEndings("\n");
        var (from, to) = (page.IndexOf(Begin, StringComparison.Ordinal), page.IndexOf(End, StringComparison.Ordinal));
        if (from < 0 || to < from) throw new InvalidOperationException($"{path} has no place for the lists.");
        var next = page[..(from + Begin.Length)] + "\n" + Lists(areas, lines) + page[to..];
        if (write) File.WriteAllText(path, next);
        else if (next != page) throw new InvalidOperationException("The lists in docs/design/cpu-gpu-parity.md are old. Write them again: --particle-parity write.");
        Console.WriteLine($"CPU and GPU particles: {areas.Sum(area => area.Both.Count)} things are the same, {lines.Length} have a line that says why not (" +
            string.Join(", ", Verdicts.Keys.Select(verdict => $"{lines.Count(line => line.Verdict == verdict)} {verdict}")) + ").");
    }

    private static List<string> Problems(IReadOnlyList<Area> areas, IReadOnlyList<Line> lines)
    {
        var problems = new List<string>();
        var known = new Dictionary<string, Line>(StringComparer.Ordinal);
        foreach (var line in lines)
        {
            if (!known.TryAdd(line.Id, line)) problems.Add($"{line.Id}: two lines.");
            if (!Verdicts.ContainsKey(line.Verdict)) problems.Add($"{line.Id}: '{line.Verdict}' is none of {string.Join(", ", Verdicts.Keys)}.");
            if (string.IsNullOrWhiteSpace(line.Why)) problems.Add($"{line.Id}: no reason.");
            if (line.Item is { } item ? !Items.ContainsKey(item) || line.Verdict is not ("gap" or "named") : line.Verdict == "gap")
                problems.Add($"{line.Id}: a gap names the item of the plan that closes it ({string.Join(", ", Items.Keys)}).");
        }
        var single = areas.SelectMany(area => area.Single).ToDictionary(item => item.Id, StringComparer.Ordinal);
        foreach (var item in single.Values)
            if (!known.TryGetValue(item.Id, out var line)) problems.Add($"{item.Id}: only {item.Has} particles have it. To say why, add a line and choose the verdict ({string.Join(", ", Verdicts.Keys)}):" +
                $"\n  {{\"id\": \"{item.Id}\", \"has\": \"{item.Has}\", \"verdict\": \"signals\", \"why\": \"...\"}},");
            else if (line.Has != item.Has) problems.Add($"{item.Id}: its line says {line.Has}, but {item.Has} particles have it.");
        problems.AddRange(known.Keys.Where(id => !single.ContainsKey(id)).Select(id => $"{id}: both have it now, or neither. Take its line away."));
        return problems;
    }

    /// <summary>A new node, module or setting on one side is found, and so is a line that has become wrong.</summary>
    private static void VerifyItFinds(IReadOnlyList<Area> areas, IReadOnlyList<Line> lines)
    {
        void Finds(string what, IReadOnlyList<Area> changed, IReadOnlyList<Line> table)
        {
            if (Problems(changed, table).Count != 1) throw new InvalidOperationException($"The check does not find {what}.");
        }
        foreach (var area in areas)
            Finds($"something new in {area.Id}", [.. areas.Where(other => other != area), area with { Single = [.. area.Single, new($"{area.Id}:New", "CPU")] }], lines);
        Finds("a line that is not needed", areas, [.. lines, new("stage:Add", "CPU", "other", "x")]);
        Finds("a line for the wrong side", areas, [lines[0] with { Has = lines[0].Has == "CPU" ? "GPU" : "CPU" }, .. lines.Skip(1)]);
        // The definitions themselves: a node that the author of a new one forgets to give to the kernels.
        var forgotten = GraphNodeDefinition.Find(new("Sin"))! with { TypeName = "Forgotten", Places = NodePlaces.Default };
        if (Stage([forgotten]).Single is not [{ Id: "stage:Forgotten", Has: "CPU" }]) throw new InvalidOperationException("The check does not find a node that only a CPU stage takes.");
    }

    /// <summary>What an author sees of a module that works on the CPU only: a kernel does not offer it, and adding it by its id names the node that is the reason.</summary>
    private static void VerifyModuleOnACard()
    {
        using var catalog = new GroupAssetCatalog(new TeamProfilesService(Path.Combine(Path.GetTempPath(), $"particle-parity-{Guid.NewGuid():N}.json")));
        var modules = catalog.CreatableAssets.Where(asset => asset.Origin == GroupAssetOrigin.Standard).ToArray();
        var (refused, offered) = (0, 0);
        foreach (var stage in new[] { "Spawn", "Update" })
        {
            var graph = new GraphWorkspaceViewModel(new UndoRedoManager(), catalog);
            graph.InitializeFromSnapshot(NodePackSampleTests.Load(UnknownNodeTests.WithPackNode()));
            Require(graph.EnterGraph(graph.Nodes.Single(node => node.Name == "Pulse (GPU)")) && graph.EnterGraph(graph.Nodes.Single(node => node.Name == stage)), "The stage opens: " + stage);
            var place = graph.CurrentPlace;
            Require(place == (stage == "Spawn" ? NodePlace.GpuSpawn : NodePlace.GpuUpdate), $"{stage} is the place {place}");
            var list = NodeCatalogViewModel.BuildEntries(graph, catalog, null).Where(entry => entry.CanCreate).Select(entry => entry.GroupAssetId).ToHashSet();
            offered += modules.Count(module => list.Contains(module.Id));
            foreach (var module in modules.Where(module => !GroupPlaces.IsUsable(module.Graph, place)))
            {
                Require(!list.Contains(module.Id), $"{place} offers {module.Name}, which does not work there.");
                var node = GroupPlaces.Problem(module.Graph, place)!.Node.Name;
                string? message = null;
                try { graph.CreateGroupAssetNode(module.Id, 0, 0); }
                catch (InvalidOperationException error) { message = error.Message; }
                Require(message?.Contains(node, StringComparison.Ordinal) == true, $"{module.Name} in {place} must be refused because of {node}: {message ?? "it was added"}");
                refused++;
            }
        }
        Require(refused > 0 && offered > 0, "The check of the modules on a card saw none.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }

    private static IReadOnlyList<Area> Areas() =>
        [Stage(GraphNodeDefinition.AuthoringCore), Kernel(), Render(GraphNodeDefinition.AuthoringCore), RenderParticle(), Attributes(), Emitter(), Types(), Cards(), Settings(), Particle(), Modules()];

    private static Area Compare(string id, string title, IEnumerable<string> cpu, IEnumerable<string> gpu)
    {
        var (left, right) = (cpu.ToHashSet(StringComparer.Ordinal), gpu.ToHashSet(StringComparer.Ordinal));
        return new(id, title, [.. left.Intersect(right).Order(StringComparer.Ordinal)],
            [.. left.Except(right).Select(name => new OneSided($"{id}:{name}", "CPU")).Concat(right.Except(left).Select(name => new OneSided($"{id}:{name}", "GPU"))).OrderBy(item => item.Id, StringComparer.Ordinal)]);
    }

    // The nodes an author can place, and the conversions a wire puts in: a family of types counts once, and the frame of a group is no node of its own.
    private static IEnumerable<GraphNodeDefinition> Nodes(IReadOnlyList<GraphNodeDefinition> all) => all.Where(node =>
        !GraphConversionRegistry.IsNeverListed(node.Kind) && node.Group != "Group boundary" && node.RendererTarget is null);

    // An enum node has one kind for each enum.
    private static string Family(GraphNodeDefinition node) => node.TypeName.LastIndexOf('_') is > 0 and var at && node.TypeName.Length - at == 33 ? node.TypeName[..at] : node.TypeName;

    private static Area Stage(IReadOnlyList<GraphNodeDefinition> all)
    {
        var nodes = Nodes(all).ToArray();
        IEnumerable<string> In(NodePlace spawn, NodePlace update) => nodes.Where(node => NodeAvailability.IsUsable(node, spawn) || NodeAvailability.IsUsable(node, update)).Select(Family);
        return Compare("stage", "Nodes in Spawn and Update", In(NodePlace.CpuSpawn, NodePlace.CpuUpdate), In(NodePlace.GpuSpawn, NodePlace.GpuUpdate));
    }

    // The operators of the kernel's own list. One that a node of the stages becomes is the same thing.
    private static Area Kernel()
    {
        var made = GpuOperationRegistry.RenderNodes().Select(item => item.Op).ToHashSet();
        var nodes = GraphNodeDefinition.AuthoringCore.Where(node => NodeAvailability.IsUsable(node, NodePlace.CpuUpdate)).Select(node => node.TypeName).ToHashSet(StringComparer.Ordinal);
        var all = GpuOperationRegistry.Operations.Select(item => (item.Key.ToString(), Both: made.Contains(item.Key) || nodes.Contains(item.Key.ToString()))).ToArray();
        return Compare("kernel", "Operators of a kernel", all.Where(item => item.Both).Select(item => item.Item1), all.Select(item => item.Item1));
    }

    private static Area Render(IReadOnlyList<GraphNodeDefinition> all)
    {
        var nodes = Nodes(all).ToArray();
        IEnumerable<string> In(NodePlace place) => nodes.Where(node => NodeAvailability.IsUsable(node, place)).Select(Family);
        return Compare("render", "Nodes in a Render Graph", In(NodePlace.CpuRender), In(NodePlace.GpuRender));
    }

    // What Render Particle gives: a sprite is compiled with each pin.
    private static Area RenderParticle()
    {
        var state = new GpuEditorState(); // as RunsOnLowering makes it for a card whose Render Graph reads the ID
        state = state with { Program = GpuBirthNumber.Keep(state.Program) };
        bool Compiles(string card, string pin, string type)
        {
            var graph = RenderGraphSchema.CreateDefault(new(card));
            var particle = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.ParticleKind);
            var output = graph.Nodes.Single(node => node.Kind.Value == RenderGraphSchema.OutputKind);
            GraphNodeSnapshot Node(string kind) => GraphNodeDefinition.Find(new(kind))! is var found ? new(Guid.NewGuid(), found.Kind, found.Name, 0, 0, found.PortType, found.PortCategory) : null!;
            var (into, through, port) = type switch
            {
                "Float" => ("size", Node("ComposeVector2"), "x"), "FloatX2" => ("size", null, ""), "FloatX3" => ("position", null, ""),
                "Color" => ("color", null, ""), _ => ("color", Node("Vector4ToColor"), "a")
            };
            var edges = graph.Connections.Where(edge => edge.TargetNodeId != output.Id || edge.TargetPortId != into).ToList();
            edges.Add(through is null ? new(particle.Id, output.Id, into, pin) : new(particle.Id, through.Id, port, pin));
            if (through is not null) edges.Add(new(through.Id, output.Id, into, GraphNodeDefinition.Find(through.Kind)!.OutputPorts?.FirstOrDefault()?.Id));
            var definition = GraphNodeDefinition.Find(new(card))!;
            var renderer = new GraphNodeSnapshot(Guid.NewGuid(), definition.Kind, definition.Name, 0, 0, definition.PortType, definition.PortCategory,
                ChildGraph: graph with { Nodes = through is null ? graph.Nodes : [.. graph.Nodes, through], Connections = edges });
            try
            {
                if (definition.IsGpuRenderer) GpuRenderGraph.Compile(renderer, state);
                else RenderGraphCompilation.Compile(renderer);
                return true;
            }
            catch (InvalidDataException error) when (error.Message.Contains("Render Particle", StringComparison.Ordinal)) { return false; }
        }
        IEnumerable<string> Of(string card) => RenderGraphContract.ParticleAttributes.Where(pin => Compiles(card, pin.Id, pin.PortType)).Select(pin => pin.Id);
        return Compare("renderParticle", "Render Particle of a sprite", Of("CpuParticleSpriteDraw"), Of("GpuParticleSpriteRenderer"));
    }

    private static Area Attributes()
    {
        static string Own(string name) => name switch { "Lifetime" => "life", _ => char.ToLowerInvariant(name[0]) + name[1..] };
        IEnumerable<string> cpu = GraphNodeDefinition.Find(new("CpuParticleAttributesInput"))!.OutputPorts!.Select(port => port.Id)
            .Union(GraphNodeDefinition.Find(new("CpuParticleAttributesOutput"))!.InputPorts!.Where(port => port.Id != "signal").Select(port => port.Id));
        return Compare("attribute", "Attributes of a particle", cpu, ParticleAbi.Attributes.Select(attribute => Own(attribute.Id)));
    }

    // Emitter Input and the values of a step against Emitter State Input.
    private static Area Emitter()
    {
        static string Own(string name) => name switch { "emitterMatrix" => "matrix", "emitterDeltaMatrix" => "deltaMatrix", _ => name };
        return Compare("emitter", "Values of the emitter and the step", GraphNodeDefinition.Find(new("CpuParticleEmitterInput"))!.OutputPorts!.Select(port => port.Id), ParticleAbi.Uniforms.Keys.Select(Own).Concat(["capacity", "seed"])); // the converter knows these two
    }

    private static Area Types() => Compare("type", "Types of a custom attribute", VariableSchema.Types.Select(type => type == "Color" ? "FloatX4" : type),
        Enum.GetValues<GpuType>().Select(type => type switch { GpuType.Float2 => "FloatX2", GpuType.Float3 => "FloatX3", GpuType.Float4 => "FloatX4", _ => type.ToString() }));

    // "Sprite" for CpuParticleSpriteDraw and GpuParticleSpriteRenderer.
    private static Dictionary<string, GraphNodeDefinition> CardsOf(string side, string context) => GraphNodeDefinition.AuthoringCore
        .Where(node => node.Namespace == "LiberaFx" && node.TypeName.StartsWith(side + "Particle", StringComparison.Ordinal) && node.RendererTarget is not null && node.RenderGraph is not null)
        .ToDictionary(node => node.TypeName[(side.Length + "Particle".Length)..].Replace("Renderer", "", StringComparison.Ordinal).Replace("Draw", "", StringComparison.Ordinal), StringComparer.Ordinal);

    private static Area Cards() => Compare("card", "Renderer cards", CardsOf("Cpu", RendererCardContext.CpuParticle).Keys, CardsOf("Gpu", RendererCardContext.GpuParticle).Keys);

    private static IEnumerable<string> Has(string name, GraphNodeDefinition node) =>
    [
        .. node.Parameters.Select(parameter => $"{name}.{parameter.Id}"), .. (node.InputPorts ?? []).Select(port => $"{name} pin {port.Id}"),
        .. (node.RenderGraph?.Outputs ?? []).Select(output => $"{name} output {output.Id}")
    ];

    private static Area Settings()
    {
        var (cpu, gpu) = (CardsOf("Cpu", RendererCardContext.CpuParticle), CardsOf("Gpu", RendererCardContext.GpuParticle));
        return Compare("setting", "Settings, pins and Render Outputs of the cards that both have", cpu.Where(card => gpu.ContainsKey(card.Key)).SelectMany(card => Has(card.Key, card.Value)),
            gpu.Where(card => cpu.ContainsKey(card.Key)).SelectMany(card => Has(card.Key, card.Value)));
    }

    private static Area Particle() => Compare("particle", "Settings and pins of the particle card", Has("particle", GraphNodeDefinition.Find(new("CpuParticle"))!), Has("particle", GraphNodeDefinition.Find(new("GpuParticle"))!));

    private static Area Modules()
    {
        var modules = new StandardGroupAssetLibrary().LoadAll(out var warnings);
        if (warnings.Count > 0) throw new InvalidOperationException(string.Join("\n", warnings));
        IEnumerable<string> In(NodePlace spawn, NodePlace update) => modules.Where(module => GroupPlaces.IsUsable(module.Graph, spawn) || GroupPlaces.IsUsable(module.Graph, update)).Select(module => module.Name);
        var stages = Compare("module", "Standard modules", In(NodePlace.CpuSpawn, NodePlace.CpuUpdate), In(NodePlace.GpuSpawn, NodePlace.GpuUpdate));
        var render = Compare("module", "", modules.Where(module => GroupPlaces.IsUsable(module.Graph, NodePlace.CpuRender)).Select(module => module.Name + " (Render Graph)"),
            modules.Where(module => GroupPlaces.IsUsable(module.Graph, NodePlace.GpuRender)).Select(module => module.Name + " (Render Graph)"));
        return stages with { Both = [.. stages.Both, .. render.Both], Single = [.. stages.Single, .. render.Single] };
    }

    private static string Lists(IReadOnlyList<Area> areas, IReadOnlyList<Line> lines)
    {
        var table = lines.ToDictionary(line => line.Id, StringComparer.Ordinal);
        var text = new StringBuilder("\n| What | Same | Another name | Gap | Signals | Other reason |\n| --- | --- | --- | --- | --- | --- |\n");
        foreach (var area in areas)
            text.Append($"| {area.Title} | {area.Both.Count} | {string.Join(" | ", Verdicts.Keys.Select(verdict => area.Single.Count(item => table[item.Id].Verdict == verdict)))} |\n");
        text.Append($"| **Together** | {areas.Sum(area => area.Both.Count)} | {string.Join(" | ", Verdicts.Keys.Select(verdict => lines.Count(line => line.Verdict == verdict)))} |\n");
        var single = areas.SelectMany(area => area.Single.Select(item => (Area: area.Id, Name: item.Id[(area.Id.Length + 1)..], item.Has, Line: table[item.Id]))).ToArray();
        void Table(string title, Func<Line, bool> which)
        {
            var rows = single.Where(item => which(item.Line)).GroupBy(item => (item.Area, item.Has, item.Line.Why)).ToArray();
            if (rows.Length == 0) return;
            text.Append($"\n### {title}\n\n| Where | What | Only on | Why |\n| --- | --- | --- | --- |\n");
            foreach (var row in rows) text.Append($"| {row.Key.Area} | {string.Join(", ", row.Select(item => $"`{item.Name}`"))} | {row.Key.Has} | {row.Key.Why} |\n");
        }
        foreach (var (item, title) in Items) Table((item == "later" ? "" : $"Item {item}: ") + title, line => line.Item == item);
        foreach (var (verdict, title) in Verdicts) Table(title, line => line.Item is null && line.Verdict == verdict);
        return text.Append('\n').ToString();
    }

    /// <summary>What only one side has, without the table (--particle-parity list).</summary>
    public static void List()
    {
        foreach (var area in Areas())
        {
            Console.WriteLine($"## {area.Id}: {area.Both.Count} the same");
            Console.WriteLine("   " + string.Join(" ", area.Both));
            foreach (var side in area.Single.GroupBy(item => item.Has)) Console.WriteLine($"  only {side.Key}: " + string.Join(", ", side.Select(item => item.Id[(area.Id.Length + 1)..])));
        }
        foreach (var module in new StandardGroupAssetLibrary().LoadAll(out _))
            foreach (var place in new[] { NodePlace.GpuUpdate, NodePlace.GpuRender })
                if (GroupPlaces.Problem(module.Graph, place) is { } problem) Console.WriteLine($"{module.Name}, {place}: {problem}");
    }
}
