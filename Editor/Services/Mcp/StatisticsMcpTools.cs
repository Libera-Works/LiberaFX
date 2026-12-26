using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #128 / #94 section 6: limits and costs for AI clients (docs/design/limits-and-costs.md). The limit registry
// (Editor/Assets/Limits/Limits.json) and a measurement of the active effect on the native runtime.
[McpServerToolType]
public sealed class StatisticsMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_limits", ReadOnly = true, OpenWorld = false)]
    [Description("List every LIBERA FX limit with class (constraint, temporary, guard), value, behavior, fix and the diagnostic codes it stands for, and the statistics counters. Compile errors end with '[limit <id>: <class>]'. In the help: what the classes mean.")]
    [McpToolHelp("List every LIBERA FX limit from the limit registry, in three classes: constraint (a real memory, graphics API, index or capacity limit, for example Unreal's 64 SRVs, Unity D3D11's 8 UAVs, the Field grid of 64 cells an axis and 32768 in all, particle capacity), temporary (a limit of the current implementation, to be lifted later) and guard (a feature that does not exist yet on that path or engine). Each limit has id, class, title, value, behavior (drop, truncate, compileError, designRule, notMeasured, reject: the call returns an error and runs nothing), description, fix and the compiler diagnostic codes it stands for. Also lists the statistics counters (drops, truncations, skips) and the limit each one cites. Compile errors end with '[limit <id>: <class>]'.")]
    public static string Limits() => JsonSerializer.Serialize(new
    {
        classes = LimitRegistry.Classes.Select(item => new { id = item.Id, title = item.Title, summary = item.Summary }),
        limits = LimitRegistry.Limits.Select(limit => new
        {
            id = limit.Id, @class = limit.Class, title = limit.Title, value = limit.Value, behavior = limit.Behavior,
            description = limit.Description, fix = limit.Fix, diagnosticCodes = limit.DiagnosticCodes
        }),
        counters = LimitRegistry.Counters.Select(counter => new
        {
            index = counter.Index, id = counter.Id, kind = counter.Kind, limit = counter.Limit, source = counter.Source,
            title = counter.Title
        })
    }, JsonOptions);

    [McpServerTool(Name = "libera_statistics", ReadOnly = true, OpenWorld = false)]
    [Description("Measure the active effect: compile it, play it from zero on the editor's native runtime for `seconds` (default 2, at most 60) at 60 frames a second, and return its costs: CPU time, particles, capacity and memory for the effect and each part, with warnings. In the help: how to read each value, and what is not measured.")]
    [McpToolHelp("Measure the active effect: compile it, play it from zero on the editor's native runtime for `seconds` (default 2, at most 60) at 60 frames a second, and return its costs. Effect: CPU time of advance (average and max ms a frame), CPU particles (last and peak), capacity and bytes (particle storage plus the systems' VMs; storage grows with the live particles in steps of 64 up to the capacity and is kept while playing). Per CPU Particle system: name, live scopes, particles, peak, capacity, bytes, dropped spawns, events and signals, and per stage (spawn, update) the path its last step ran on: path 'batch' (blocks of 32 particles, fast) or 'interpreter' with reason (gameIo, enumSelect, logical, branchGuard, statefulNode, customNodeState, particleRead, operation, signalFlow, boundCustomInput, columns, outOfMemory, spawnNeedsUpdate, events, valueError, timeContext, disabled), a readable reasonText, the node that caused it (nodeId, nodeName) and the particle evaluations on each path (batchedRuns, interpretedRuns) and, for a batched Update, the threads its last step ran on (lanes: large systems split their Update over several threads with the same result); the interpreter is far slower, so move or replace that node to speed the effect up. Counters: every drop, truncation and skip with the limit id and class that caused it (signalValueRejects: valued signal firings over the per-frame limit, game-signal-values-per-frame); nothing is thinned out silently. GPU batching (#274, #278, gpuBatch): per GPU Particle system of a Spawnable template, batch 'batch' (its particles live in the shared GPU pool of its program content, shared by every effect and package that runs it, and the engines step each pool once per kernel a frame) or 'perInstance' with reason (topology, constraints, events, pointSetPublish, particleFields, instanceFluid, worldFields) and reasonText: these are current limits of the batch, being extended, not advice to avoid nodes. storage: 'sharedGpuPool' or 'own'; slotBytes: the particle and custom-data bytes one running system takes (an emptied pool is kept 2 s, then freed). engines: the same per engine (unreal, godot, unity). gpuInstructions (#395): the instructions the GPU runs per particle, from the compiled package: spawn and update of a GPU Particle system, renderGraphs with one number per renderer (CPU Particle and Direct Draw renderers have only that); compare two versions of a graph with it, it is no time. Materials (#300, unmerged): the Sprite, Model and Decal Renderers (nodeId, name) whose Engine Material has a parameter wired to the graph, with the reason: every effect then keeps its own material and its draws do not merge with other effects; a constant parameter, or per-particle colour, keeps them merged. GPU time, GPU particles, vertices and the engine counters (fluid memory cap, visibility skip) are measured by the engines, not here (they read 0). Budget (#233, opt-in): the effect's budget group, priority and whenOver and its costs (1 effect, peak CPU particles); with `profilePath` (a .lfxprofile) the effect plays inside an effect world with that profile's budget at `tier` and the result says why it would disappear: runFrames / hiddenFrames / stoppedFrames, firstReducedSeconds, reason (worldEffects, worldCpuParticles, worldGpuParticles, groupEffects, groupCpuParticles, groupGpuParticles) and reasonText (\"group Ambient cpuParticles (812 of 500)\"), and the world's and its group's usage against their limits (limit null = unlimited). Without a profile, or with one without budget numbers, every limit is unlimited and nothing is reduced. Schedule: what a game's parallel effect world orders this effect by when it runs many effects over several threads: work (the runtime's work estimate: program nodes plus live CPU particles), weight (the cost weight the compiler wrote into the package: used for the first frames, before the effect is timed) and measuredMs (the smoothed measured advance time inside an effect world: from the one-thread run of cpuCost; 0 with cpuCost false, as the statistics run plays without an effect world). CPU cost (#271, `cpuCost`, default true): what the effect's CPU side costs on this machine in the editor's native runtime, inside an effect world, after a 1 s warm-up that is not counted (an effect that ends within it is measured over its whole life: warmupSkipped), timing `seconds` of frames, measured twice: on 1 thread (the effect's own cost, as when a busy game gives it one thread) and on up to 8 threads (the editor's worker threads as lanes, as a game hands them over). Each run: threads, frames, meanMs / p95Ms / maxMs a frame, the mean ms a frame of particlesMs (CPU particle systems' steps, Field reads and writes inside them included), childrenMs (Spawnable children: spawn and retirement), fieldTopologyMs (World Fields, Point Sets and their topologies; inside it worldFieldsMs is the World Fields' part, and inside that lingeringWindMs, the wind Fields with Linger leave, and simulationFieldsMs, the steps of the Simulation Fields' velocity grids) and restMs (\"Spawn, Signals and the rest\": the parent graph, Spawn and Signal routing, scheduling; the mean minus the sections), meanParticles and peakParticles. Also compiledWeight (the #251 estimate, to compare with the measured ms), machine (the CPU's name), logicalCores and a caveat: rendering, the GPU and the engine's hand-off are not included, and console or other CPUs give other numbers, so compare before and after on the same quiet machine. The shared timeline (and the engine previews it drives) is paused while it runs and plays on afterwards; one measurement at a time. instanceGroups (#264): how the CPU particle worlds of one Spawnable Group's instances (a launcher's hits) advanced together in the statistics run's last advance that ran a group: path 'threads' (on the game's threads) or one after another with reason (oneThread: no threads given, as in the statistics run; small: too few particles; projectCustomNode: a project custom node not declared worker-safe, nodeId; phaseTimers; disabled; notRun: no two instances yet), reasonText, worlds (the largest group), lanes, groups and serialGroups (since the start). The Preview panel's Statistics card shows the same numbers.")]
    public static async Task<string> Measure(ActiveGraphProvider graphs, EditorPlayback playback,
        [Description("How long to play the effect, in seconds (0 < seconds <= 60).")] double seconds = 2,
        [Description("Optional: a runtime profile (.lfxprofile) whose budget the measurement plays under (#233).")] string? profilePath = null,
        [Description("Optional: the quality tier to play at, 0 Low .. 4 Cinematic (default High).")] int? tier = null,
        [Description("Also measure the CPU cost on this machine on 1 thread and several (#271; default true; pauses the timeline while it runs).")] bool cpuCost = true)
    {
        var root = await ChatMcpExecution.InvokeAsync(() => graphs.Graph.Document.CreateSnapshot());
        IDisposable? hold = null;
        try
        {
            var library = PreviewNativeLibrary.ResolveLibraryPath();
            var profile = string.IsNullOrWhiteSpace(profilePath) ? null : await File.ReadAllTextAsync(profilePath);
            if (cpuCost) hold = await ChatMcpExecution.InvokeAsync(() => playback.Hold("Timeline.HoldMeasuring"));
            var report = await Task.Run(() => EffectStatisticsMeasurement.Measure(root, library, seconds, 60, profile, tier, cpuCost));
            return JsonSerializer.Serialize(Describe(report), JsonOptions);
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or
            NotSupportedException or DllNotFoundException or EntryPointNotFoundException or IOException or
            UnauthorizedAccessException)
        {
            throw new McpException(ex is NativeHostException { Failure: { } failure, NeedsGameCode: false } ? failure.Sentence(root) : ex.Message);
        }
        finally
        {
            if (hold is not null) await ChatMcpExecution.InvokeAsync(() => { hold.Dispose(); return true; });
        }
    }

    internal static object Describe(EffectStatisticsReport report) => new
    {
        seconds = report.Seconds,
        frames = report.Frames,
        cpu = new
        {
            averageMs = report.AdvanceAverageMs,
            maxMs = report.AdvanceMaxMs,
            particles = report.Last.CpuParticles,
            peakParticles = report.PeakCpuParticles,
            capacity = report.Last.CpuCapacity,
            bytes = report.Last.CpuBytes,
            systems = report.Last.Systems,
            scopes = report.Last.Scopes
        },
        // #251 (thread-provider.md §6a/§6b): what a parallel effect world orders this effect by in a game.
        schedule = new
        {
            work = report.Last.ScheduleWork,
            weight = report.Last.ScheduleWeight,
            // #271: the one-thread cost run plays through an effect world, which measures it (0 without cpuCost).
            measuredMs = report.CpuCost?.Single.ScheduleMs ?? report.Last.ScheduleCostNs / 1e6
        },
        // #264: how one Spawnable's instance worlds advanced together, and why one after another when they did.
        instanceGroups = report.Last.Groups is not { } groups ? null : new
        {
            path = groups.Fallback == CpuGroupFallback.None ? "threads" : CpuGroupFallbackText.Id(groups.Fallback),
            reason = groups.Fallback is CpuGroupFallback.None or CpuGroupFallback.NotRun ? null : CpuGroupFallbackText.Id(groups.Fallback),
            reasonText = groups.Fallback == CpuGroupFallback.None ? null : CpuGroupFallbackText.Describe(groups.Fallback),
            nodeId = groups.Fallback == CpuGroupFallback.ProjectCustomNode ? groups.Node : (Guid?)null,
            worlds = groups.Worlds, lanes = groups.Lanes, groups = groups.Groups, serialGroups = groups.SerialGroups
        },
        systems = report.Systems.Select(system => new
        {
            systemId = system.SystemId, name = system.Name, scopes = system.Scopes, particles = system.Particles,
            peakParticles = system.PeakParticles, capacity = system.Capacity, bytes = system.Bytes,
            droppedSpawns = system.DroppedSpawns, droppedEvents = system.DroppedEvents, droppedSignals = system.DroppedSignals,
            spawn = DescribePath(system.Spawn), update = DescribePath(system.Update)
        }),
        counters = report.Counters.Select(counter => new
        {
            id = counter.Id, kind = counter.Kind, title = counter.Title, source = counter.Source, value = counter.Value,
            limit = counter.LimitId, limitClass = counter.LimitClass
        }),
        // #274: per GPU Particle system of a Spawnable template, whether its instances run together.
        gpuBatch = (report.GpuBatch ?? []).Select(row => new
        {
            templateId = row.TemplateId, template = row.TemplateName, systemId = row.SystemId, name = row.Name,
            batch = row.Batched ? "batch" : "perInstance", reason = row.Batched ? null : row.Batch,
            reasonText = row.Text,
            // #278: the bytes one running system takes, in its shared GPU pool's slot when batched, else its own buffers.
            storage = row.Batched ? "sharedGpuPool" : "own", slotBytes = row.SlotBytes,
            engines = row.Engines.ToDictionary(engine => engine.Key, engine => new
            {
                batch = engine.Value == "batch" ? "batch" : "perInstance",
                reason = engine.Value == "batch" ? null : engine.Value,
                reasonText = engine.Value == "batch" ? null : GpuBatchReport.Describe(engine.Value)
            })
        }),
        // #225: named attributes of GPU particles that nothing writes: not stored, every reader gets 0.
        gpuUnwrittenAttributes = (report.GpuUnwritten ?? []).Select(row => new { systemId = row.SystemId, name = row.Name, attributes = row.Attributes }),
        // #395: what the GPU runs per particle; a CPU or Direct Draw renderer has only its Render Graph.
        gpuInstructions = (report.GpuInstructions ?? []).Select(row => new { nodeId = row.NodeId, name = row.Name, spawn = row.Spawn, update = row.Update, renderGraphs = row.RenderGraphs }),
        // #300: the Sprite, Model and Decal Renderers whose draws do not merge with other effects, and why.
        unmerged = (report.Unmerged ?? []).Select(row => new { nodeId = row.NodeId, name = row.Name, reason = row.Reason }),
        budget = report.Budget?.Describe(),
        cpuCost = report.CpuCost is { } cost ? new
        {
            single = DescribeRun(cost.Single),
            parallel = cost.Parallel is { } parallel ? DescribeRun(parallel) : null,
            warmupSeconds = cost.WarmupSeconds,
            warmupSkipped = cost.WarmupSkipped,
            compiledWeight = cost.CompiledWeight,
            machine = cost.Machine,
            logicalCores = cost.LogicalCores,
            caveat = EffectCpuCostReport.Caveat
        } : null,
        notMeasuredHere = new[] { "gpuTime", "gpuParticles", "vertices", "fluidDrops", "visibilitySkips", "rendererMissing", "gpuEventSpawns" }
    };

    // #271: one run of the CPU cost measurement.
    private static object DescribeRun(CpuCostRun run) => new
    {
        threads = run.Threads, frames = run.Frames, meanMs = run.MeanMs, p95Ms = run.P95Ms, maxMs = run.MaxMs,
        particlesMs = run.ParticlesMs, childrenMs = run.ChildrenMs, fieldTopologyMs = run.FieldTopologyMs,
        worldFieldsMs = run.WorldFieldsMs, lingeringWindMs = run.LingeringWindMs, simulationFieldsMs = run.SimulationFieldsMs,
        restMs = run.RestMs, meanParticles = run.MeanParticles, peakParticles = run.PeakParticles
    };

    // #151: the stage's path (batch or interpreter) and why.
    private static object? DescribePath(StatisticsStagePath? path) => path is null ? null : new
    {
        path = path.Fallback switch { CpuBatchFallback.None => "batch", CpuBatchFallback.NotRun => "notRun", _ => "interpreter" },
        reason = path.Batched ? null : CpuBatchFallbackText.Id(path.Fallback),
        reasonText = path.Batched ? null : CpuBatchFallbackText.Describe(path.Fallback),
        nodeId = path.Node, nodeName = path.NodeName, batchedRuns = path.BatchedRuns, interpretedRuns = path.InterpretedRuns,
        lanes = path.Lanes
    };
}
