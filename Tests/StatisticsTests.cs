using LiberaFx.Services.Assets;
using System.Runtime.InteropServices;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;

namespace LiberaFx.Tests;

// #128 / #94 section 6 (docs/design/limits-and-costs.md): the limit registry (Editor/Assets/Limits/Limits.json) as the editor,
// the MCP tools and the native runtime read it, and an effect's statistics through the C ABI the engines use.
internal static class StatisticsTests
{
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate uint LimitCount();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int LimitInfo(uint index, out nint id, out uint limitClass, out nint title, out nint value);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    private delegate int CounterInfo(uint counter, out nint id, out nint kind, out nint limit, out byte engine);

    public static void Limits()
    {
        // Three classes, each with entries; every counter names a known limit (or none).
        Require(LimitRegistry.Classes.Select(item => item.Id).SequenceEqual(["temporary", "guard", "constraint"]), "classes");
        foreach (var klass in LimitRegistry.Classes)
            Require(LimitRegistry.Limits.Any(limit => limit.Class == klass.Id), "no limit of class " + klass.Id);
        Require(LimitRegistry.Get("unreal-srv-64").Class == LimitRegistry.Constraint &&
                LimitRegistry.Get("unity-d3d11-uav-8").Class == LimitRegistry.Constraint &&
                LimitRegistry.Get("field-grid-cells").Class == LimitRegistry.Constraint, "API and grid limits are real constraints");
        Require(LimitRegistry.ForDiagnostic("RegisterWords")?.Id == "gpu-registers" &&
                LimitRegistry.ForDiagnostic("NoSuchCode") is null, "diagnostic codes map to limits");
        // The GPU particle kernel binds 4 texture slots; a fifth is a compile error that cites gpu-texture-slots.
        Require(LimitRegistry.ForDiagnostic("TextureSlots")?.Id == "gpu-texture-slots" &&
                LimitRegistry.Get("gpu-texture-slots").Class == LimitRegistry.Constraint &&
                LimitRegistry.CiteDiagnostic("TextureSlots") == " [limit gpu-texture-slots: real constraint]", "texture slot limit");
        var sample = LiberaFx.Converter.Gpu.GpuSamples.CreateCurlCloud(64);
        LiberaFx.Converter.Gpu.ResourceDeclaration Texture(int index) => new() { Id = "texture" + index, Kind = LiberaFx.Converter.Gpu.ResourceKind.Texture2D };
        var four = sample with { Resources = [.. Enumerable.Range(0, 4).Select(Texture)] };
        var five = sample with { Resources = [.. Enumerable.Range(0, 5).Select(Texture)] };
        Require(LiberaFx.Converter.Gpu.GpuCompiler.Validate(four).All(item => item.Code != "TextureSlots") &&
                LiberaFx.Converter.Gpu.GpuCompiler.Validate(five).Any(item => item.Code == "TextureSlots"), "a fifth texture slot is a compile error");
        Require(LimitRegistry.Cite("field-grid-cells") == " [limit field-grid-cells: real constraint]", "citation: " + LimitRegistry.Cite("field-grid-cells"));
        Require(LimitRegistry.CiteDiagnostic("WorkBudget") == " [limit gpu-work-budget: temporary limit]", "diagnostic citation");

        // A compile error cites its limit.
        try
        {
            LimitRegistry.Get("no-such-limit");
            throw new Exception("unknown limit must throw");
        }
        catch (KeyNotFoundException) { }

        // The native runtime reads the same registry (LbLimits.generated.h).
        var library = NativeLibrary.Load(PreviewNativeLibrary.ResolveLibraryPath());
        T Export<T>(string name) where T : Delegate => Marshal.GetDelegateForFunctionPointer<T>(NativeLibrary.GetExport(library, name));
        var count = Export<LimitCount>("libera_limit_count")();
        Require(count == LimitRegistry.Limits.Count, $"native limit count {count} != {LimitRegistry.Limits.Count}: run python Tools/Write-LimitsHeader.py");
        var info = Export<LimitInfo>("libera_limit_info");
        string[] classes = ["temporary", "guard", "constraint"];
        for (var index = 0u; index < count; ++index)
        {
            Require(info(index, out var id, out var klass, out _, out _) == 0, "limit_info");
            var limit = LimitRegistry.Limits[(int)index];
            Require(Marshal.PtrToStringUTF8(id) == limit.Id && classes[klass] == limit.Class, "native limit " + limit.Id + " differs");
        }
        Require(info(count, out _, out _, out _, out _) != 0, "limit_info past the end must fail");
        var counter = Export<CounterInfo>("libera_statistics_counter_info");
        foreach (var entry in LimitRegistry.Counters)
        {
            Require(counter((uint)entry.Index, out var id, out _, out var limit, out var engine) == 0, "counter_info");
            Require(Marshal.PtrToStringUTF8(id) == entry.Id && Marshal.PtrToStringUTF8(limit) == entry.Limit &&
                    (engine == 1) == (entry.Source == "engine"), "native counter " + entry.Id + " differs");
        }
        Console.WriteLine($"Limits: {count} limits, {LimitRegistry.Counters.Count} counters, native registry matches.");
    }

    public static void Statistics()
    {
        var library = PreviewNativeLibrary.ResolveLibraryPath();
        var root = LoadSample("CpuFountain");

        // The fountain within its capacity: particles, bytes and time, no drops.
        var report = EffectStatisticsMeasurement.Measure(root, library, 1);
        Require(report.Frames == 60 && report.Last.AdvanceCount >= 60 && report.AdvanceMaxMs > 0, "advance timing");
        Require(report.Last.CpuParticles > 0 && report.PeakCpuParticles >= report.Last.CpuParticles &&
                report.Last.CpuCapacity >= report.Last.CpuParticles && report.Last.CpuBytes > 0, "CPU particles and bytes");
        Require(report.Systems.Count > 0 && report.Systems.All(system => system.Name.Length > 0 && !Guid.TryParse(system.Name, out _)),
            "systems carry their node names");
        Require(report.Systems.Sum(system => (long)system.Particles) == (long)report.Last.CpuParticles, "systems sum to the effect");
        Require(!report.HasDrops, "the fountain must not drop: " + string.Join("; ", report.Lines()));

        // #151: every stage says which path it ran on; the fountain's stages run on the batch path.
        Require(report.Systems.All(system => system.Update is { Fallback: CpuBatchFallback.None, BatchedRuns: > 0 } &&
                                             system.Spawn is { Fallback: CpuBatchFallback.None }),
            "the fountain runs on the batch path: " + string.Join("; ", report.Lines()));
        Require(!report.Lines().Any(line => line.Contains("interpreter")), "a batched effect shows no interpreter line");
        var fountainJson = JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(report));
        Require(fountainJson.Contains("\"update\":{\"path\":\"batch\""), "MCP reports the batch path: " + fountainJson);
        // A stage on the interpreter names its reason in the panel and in MCP: Loop Clock in the fountain's Update.
        var events = EffectStatisticsMeasurement.Measure(WithLoopClock(root), library, 1);
        var interpreted = events.Systems.SelectMany(system => new[] { system.Spawn, system.Update })
            .Where(path => path is { Batched: false, Fallback: not CpuBatchFallback.NotRun }).ToArray();
        Require(interpreted.Length > 0 && interpreted.All(path => path!.InterpretedRuns > 0 && CpuBatchFallbackText.Describe(path.Fallback).Length > 0),
            "an interpreted stage reports its reason: " + string.Join("; ", events.Lines()));
        Require(events.Lines().Any(line => line.Contains("Update: interpreter (reason: a Logical node")), "the panel names the reason");
        // #151: the run after each edit finds the same, and says it in the editor's language on the particle, its stage and the node.
        var clocked = WithLoopClock(root);
        var slow = EffectLengthMeasurement.Measure(clocked, library, maximumSeconds: 1).SlowStages ?? [];
        Require(slow.Count > 0 && slow.All(stage => stage is { Update: true, Reason: CpuBatchFallback.Logical, Node: not null }), "the run after an edit finds the slow stages");
        Require(EffectLengthMeasurement.Measure(root, library, maximumSeconds: 1).SlowStages is null or { Count: 0 }, "the fountain has none");
        var notes = StageNotes.Of(slow, clocked);
        Require(notes.Count == 3 * slow.Count && notes[slow[0].System].Text.Contains("Loop Clock") && notes[slow[0].Node!.Value].Text.Length > 0, "the notes: " + string.Join("; ", notes.Values));
        var text = LiberaFx.Services.Settings.LocalizationService.Shared;
        var language = text.SelectedLanguage;
        text.SelectedLanguage = text.Languages.First(item => item.Id == "en");
        var told = Enum.GetValues<CpuBatchFallback>().Where(reason => text.GetOrDefault("StagePath.Reason." + reason, "") != "").ToArray();
        Require(told.Length == 11 && told.All(reason => text.Get("StagePath.Reason." + reason) == CpuBatchFallbackText.Describe(reason)), "the reasons in the editor are the ones that MCP says");
        text.SelectedLanguage = language;
        var eventsJson = JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(events));
        Require(eventsJson.Contains("\"path\":\"interpreter\"") && eventsJson.Contains("\"reasonText\":\""), "MCP names the reason");
        Console.WriteLine("Statistics paths: " + string.Join("; ", events.Lines().Where(line => line.Contains(": "))));

        // Capacity 8: the spawns that do not fit are dropped and counted, per system and per effect, and cite the limit.
        var small = SetCapacity(root, 8);
        var dropped = EffectStatisticsMeasurement.Measure(small, library, 1);
        var spawns = dropped.Counters.Single(counter => counter.Id == "cpuSpawns");
        Require(spawns.Value > 0 && spawns.LimitId == "cpu-particle-capacity" && spawns.LimitClass == LimitRegistry.Constraint,
            "capacity drops must be counted with their limit");
        Require(dropped.Systems.Sum(system => (long)system.DroppedSpawns) == (long)spawns.Value, "per-system drops sum to the effect");
        Require(dropped.Systems.All(system => system.Particles <= system.Capacity && system.Capacity == 8 * system.Scopes),
            "capacity 8 per scope");
        Require(dropped.Lines().Any(line => line.Contains("[limit cpu-particle-capacity: real constraint]")), "panel cites the limit");
        Require(dropped.Counters.Single(counter => counter.Id == "fluidDrops").Value == 0, "engine counters read 0 in the editor");

        // The MCP description of the same report.
        var json = JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(dropped));
        Require(json.Contains("\"cpuSpawns\"") && json.Contains("cpu-particle-capacity"), "MCP report");
        Require(LiberaFx.Services.Mcp.StatisticsMcpTools.Limits().Contains("\"unity-d3d11-uav-8\""), "MCP limits");
        // #274: a GPU Particle in a Spawnable template reports whether its instances run together, through Core.
        var children = EffectStatisticsMeasurement.Measure(DrawOrderTests.GpuChildrenDocument(), library, 0.1);
        Require(children.GpuBatch is [{ Batch: "batch", Name: "Child sparks", TemplateName: "Child" }],
            "the GPU children template batches: " + string.Join("; ", children.GpuBatch?.Select(row => $"{row.TemplateName}/{row.Name}: {row.Batch}") ?? []));
        Require(!children.Lines().Any(line => line.Contains("one dispatch per instance")) &&
            children.Lines().Count(line => line.StartsWith("Shared GPU pools: ", StringComparison.Ordinal) && line.Contains("Child sparks")) == 1,
            "a batched template has a shared GPU pools line and no per-instance line (#278: every engine batches): " +
            string.Join(" | ", children.Lines()));
        var childrenJson = JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(children));
        Require(childrenJson.Contains("\"gpuBatch\":[{") && childrenJson.Contains("\"batch\":\"batch\""), "MCP gpuBatch: " + childrenJson);
        Require(childrenJson.Contains("\"storage\":\"sharedGpuPool\"") && childrenJson.Contains("\"slotBytes\":") &&
            children.GpuBatch is [{ Engines: var engines, SlotBytes: > 0 }] && engines.Values.All(engine => engine == "batch"),
            "MCP gpuBatch: every engine batches, in the shared GPU pool: " + childrenJson);
        // #395: what the GPU runs for each particle, with the packets' own counts.
        Require(children.GpuInstructions is [{ Name: "Child sparks", Spawn: > 0, Update: > 0, RenderGraphs: [> 0] } counted] &&
            children.Lines().Contains($"GPU Child sparks: Spawn {counted.Spawn}, Update {counted.Update}, Render Graph {counted.RenderGraphs[0]} instructions per particle") &&
            childrenJson.Contains("\"gpuInstructions\":[{"), "the GPU instructions of the children: " + string.Join(" | ", children.Lines()));
        var splash = EffectStatisticsMeasurement.Measure(BundledSamples.Open("ReferenceSplash"), library, 0.1);
        Require(splash.GpuInstructions is { Count: > 0 } drawn && drawn.All(row => row is { Spawn: null, Update: null, RenderGraphs: [> 0] }) &&
            splash.Lines().Count(line => line.Contains(": Render Graph ") && line.EndsWith(" instructions per particle", StringComparison.Ordinal)) == drawn.Count,
            "CPU particles have the instructions of their Render Graph: " + string.Join(" | ", splash.Lines()));
        // #225: a named attribute nothing writes is in the report, with its system.
        Require(children.GpuUnwritten is [] && childrenJson.Contains("\"gpuUnwrittenAttributes\":[]"), "every attribute of the children is written");
        var spare = EffectStatisticsMeasurement.Measure(DrawOrderTests.GpuChildrenDocument(change: program => program with
            { Attributes = [.. program.Attributes, new("Heat", LiberaFx.Converter.Gpu.GpuType.Float)] }), library, 0.1);
        Require(spare.GpuUnwritten is [{ Name: "Child sparks", Attributes: ["Heat"] }] && spare.GpuBatch![0].SlotBytes == children.GpuBatch![0].SlotBytes &&
            spare.Lines().Count(line => line == "GPU Child sparks: nothing writes Heat, so it is not stored and reads 0") == 1 &&
            JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(spare)).Contains("\"attributes\":[\"Heat\"]"),
            "the report names Heat: " + string.Join(" | ", spare.Lines()));
        // #300: a wired Engine Material parameter is named with its renderer, through Core as in the engines.
        Require(children.Unmerged is [], "a package without wired material parameters merges");
        var wiredDirectory = Directory.CreateTempSubdirectory("liberafx-unmerged").FullName;
        try
        {
            var wired = EffectStatisticsMeasurement.Measure(AuthoredLifecycleTests.VerifyPreset(wiredDirectory), library, 0.1);
            Require(wired.Unmerged is [{ Name.Length: > 0 } row] && row.Reason.StartsWith("builtin:unlit-color: ", StringComparison.Ordinal) &&
                row.Reason.Contains(" Color:") && wired.Lines().Count(line => line.StartsWith("Not merged: ", StringComparison.Ordinal)) == 1,
                "the wired Color keeps a material per effect: " + string.Join(" | ", wired.Lines()));
            Require(JsonSerializer.Serialize(LiberaFx.Services.Mcp.StatisticsMcpTools.Describe(wired)).Contains("\"unmerged\":[{"), "MCP unmerged");
        }
        finally { Directory.Delete(wiredDirectory, true); }
        foreach (var reason in new[] { "topology", "constraints", "events", "pointSetPublish", "particleFields", "instanceFluid", "worldFields" })
            Require(GpuBatchReport.Describe(reason) != reason, "a text for the batch reason " + reason);
        Console.WriteLine($"Statistics: {report.Last.CpuParticles} particles, {report.AdvanceAverageMs:0.000} ms a frame; " +
                          $"capacity 8 dropped {spawns.Value} spawns.");
    }

    private static GraphSnapshot LoadSample(string name)
    {
        var path = Path.Combine(AppContext.BaseDirectory, "Assets", "Samples", name + ".lfxproj");
        using var stream = new MemoryStream(File.ReadAllBytes(path));
        RenderTargets.ResetCurrent();
        return ProjectDocumentReader.LoadAsync(stream).GetAwaiter().GetResult().Graph;
    }

    private static GraphSnapshot WithLoopClock(GraphSnapshot graph) => graph with
    {
        Nodes = graph.Nodes.Select(node =>
        {
            if (node.ChildGraph is not { } child) return node;
            if (CpuParticleSchema.Name(node.Kind) != "CpuParticleUpdate") return node with { ChildGraph = WithLoopClock(child) };
            var clock = GraphNodeDefinition.All.Single(item => item.TypeName == "LoopClock");
            return node with { ChildGraph = child with { Nodes = [.. child.Nodes,
                new(Guid.NewGuid(), clock.Kind, clock.Name, 0, 0, clock.PortType, clock.PortCategory)] } };
        }).ToArray()
    };

    private static GraphSnapshot SetCapacity(GraphSnapshot graph, int capacity) => graph with
    {
        Nodes = graph.Nodes.Select(node =>
        {
            var changed = node.ChildGraph is { } child ? node with { ChildGraph = SetCapacity(child, capacity) } : node;
            if (!CpuParticleSchema.IsContainer(node.Kind)) return changed;
            var parameters = (node.Parameters ?? []).Where(parameter => parameter.Id != "capacity").ToList();
            parameters.Add(new("capacity", "int", JsonSerializer.SerializeToElement(capacity)));
            return changed with { Parameters = parameters };
        }).ToArray()
    };

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new Exception("Statistics: " + message);
    }
}
