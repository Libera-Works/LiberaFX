using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Preview;
using LiberaFx.ViewModels.Graph;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #128 / #94 section 6: limits and costs for AI clients (docs/design/limits-and-costs.md). The limit registry
// (Assets/Limits/Limits.json) and a measurement of the active effect on the native runtime.
[McpServerToolType]
public sealed class StatisticsMcpTools
{
    private static readonly JsonSerializerOptions JsonOptions = new(JsonSerializerDefaults.Web);

    [McpServerTool(Name = "libera_limits", ReadOnly = true, OpenWorld = false)]
    [Description("List every LIBERA FX limit from the limit registry, in three classes: constraint (a real memory, graphics API, index or capacity limit, for example Unreal's 64 SRVs, Unity D3D11's 8 UAVs, the Field grid of 64 cells an axis and 32768 in all, particle capacity), temporary (a limit of the current implementation, to be lifted later) and guard (a feature that does not exist yet on that path or engine). Each limit has id, class, title, value, behavior (drop, truncate, compileError, designRule, notMeasured, reject: the call returns an error and runs nothing), description, fix and the compiler diagnostic codes it stands for. Also lists the statistics counters (drops, truncations, skips) and the limit each one cites. Compile errors end with '[limit <id>: <class>]'.")]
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
    [Description("Measure the active effect: compile it, play it from zero on the editor's native runtime for `seconds` (default 2, at most 60) at 60 frames a second, and return its costs. Effect: CPU time of advance (average and max ms a frame), CPU particles (last and peak), capacity and bytes (particle storage plus the systems' VMs; storage grows with the live particles in steps of 64 up to the capacity and is kept while playing). Per CPU Particle system: name, live scopes, particles, peak, capacity, bytes, dropped spawns, events and signals. Counters: every drop, truncation and skip with the limit id and class that caused it; nothing is thinned out silently. GPU time, GPU particles, vertices and the engine counters (fluid memory cap, visibility skip) are measured by the engines, not here (they read 0). The Preview panel's Statistics card shows the same numbers.")]
    public static async Task<string> Measure(ActiveGraphProvider graphs,
        [Description("How long to play the effect, in seconds (0 < seconds <= 60).")] double seconds = 2)
    {
        var root = await ChatMcpExecution.InvokeAsync(() => graphs.Graph.Document.CreateSnapshot());
        try
        {
            var library = PreviewNativeLibrary.ResolveLibraryPath();
            var report = await Task.Run(() => EffectStatisticsMeasurement.Measure(root, library, seconds));
            return JsonSerializer.Serialize(Describe(report), JsonOptions);
        }
        catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or InvalidDataException or
            NotSupportedException or DllNotFoundException or EntryPointNotFoundException)
        {
            throw new McpException(ex.Message);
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
        systems = report.Systems.Select(system => new
        {
            systemId = system.SystemId, name = system.Name, scopes = system.Scopes, particles = system.Particles,
            peakParticles = system.PeakParticles, capacity = system.Capacity, bytes = system.Bytes,
            droppedSpawns = system.DroppedSpawns, droppedEvents = system.DroppedEvents, droppedSignals = system.DroppedSignals
        }),
        counters = report.Counters.Select(counter => new
        {
            id = counter.Id, kind = counter.Kind, title = counter.Title, source = counter.Source, value = counter.Value,
            limit = counter.LimitId, limitClass = counter.LimitClass
        }),
        notMeasuredHere = new[] { "gpuTime", "gpuParticles", "vertices", "fluidDrops", "visibilitySkips" }
    };
}
