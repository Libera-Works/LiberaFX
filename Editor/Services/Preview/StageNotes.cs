using LiberaFx.Models.Graph;
using LiberaFx.Services.Settings;

namespace LiberaFx.Services.Preview;

/// <summary>#151: a Spawn or Update that calculated its particles one by one while the editor played the effect, why, and the node that caused it (null when it is no single one).</summary>
public sealed record SlowStage(Guid System, bool Update, CpuBatchFallback Reason, Guid? Node);

/// <summary>What a card says of it: a short line on the card, and the whole sentence for the Inspector and the tooltip.</summary>
public sealed record StageNote(string Short, string Text);

/// <summary>#151: the slow stages of one run, and the cards that tell of them: the particle, its stage, and the node that is the cause.</summary>
public static class StageNotes
{
    // What the graph decides, and an author can change. The others last one step, follow from the other stage, or are the host's.
    private static bool IsOfGraph(CpuBatchFallback reason) => reason is not (CpuBatchFallback.None or CpuBatchFallback.NotRun or CpuBatchFallback.Disabled or CpuBatchFallback.OutOfMemory or
        CpuBatchFallback.SpawnNeedsUpdate or CpuBatchFallback.Events or CpuBatchFallback.ValueError or CpuBatchFallback.TimeContext);

    internal static void Collect(EditorNativeHostSession host, Dictionary<(Guid System, bool Update), SlowStage> into)
    {
        if (!host.SupportsStatistics) return;
        foreach (var system in host.ReadStatistics().SystemList)
        {
            Add(system.SystemId, system.Spawn, update: false);
            Add(system.SystemId, system.Update, update: true);
        }

        void Add(Guid id, NativeStagePath? path, bool update)
        {
            if (path is { InterpretedRuns: > 0 } && IsOfGraph(path.Fallback))
                into[(id, update)] = new(id, update, path.Fallback, path.Node == Guid.Empty ? null : path.Node);
        }
    }

    /// <summary>The notes by the card that shows them, in the language of the editor.</summary>
    public static IReadOnlyDictionary<Guid, StageNote> Of(IReadOnlyList<SlowStage> stages, GraphSnapshot graph)
    {
        if (stages.Count == 0) return new Dictionary<Guid, StageNote>();
        var text = LocalizationService.Shared;
        var nodes = new Dictionary<Guid, GraphNodeSnapshot>();
        Add(graph);
        var notes = new Dictionary<Guid, List<(string Short, string Text)>>();
        foreach (var stage in stages)
        {
            if (!nodes.TryGetValue(stage.System, out var system)) continue;
            // A node of a formula is not seen: the card that has the formula tells of it.
            var cause = stage.Node is { } id && nodes.TryGetValue(id, out var found) ? found.ExpressionOwner is { } owner ? nodes.GetValueOrDefault(owner.NodeId) : found : null;
            var card = system.ChildGraph?.Nodes.FirstOrDefault(node => CpuParticleSchema.Name(node.Kind) == (stage.Update ? "CpuParticleUpdate" : "CpuParticleSpawn"));
            var name = text.Get(stage.Update ? "Cpu.Flow.Update" : "Cpu.Flow.Spawn");
            var reason = text.Get("StagePath.Reason." + stage.Reason);
            var sentence = cause is null || cause.Id == system.Id || cause.Id == card?.Id ? text.Get("StagePath.Text", name, reason) : text.Get("StagePath.TextNode", name, reason, cause.Name);
            Note(system.Id, text.Get("StagePath.Short", name), sentence);
            if (card is not null) Note(card.Id, text.Get("StagePath.Short", name), sentence);
            if (cause is not null && cause.Id != system.Id && cause.Id != card?.Id) Note(cause.Id, text.Get("StagePath.CauseShort", name), text.Get("StagePath.Cause", name, system.Name, reason));
        }
        return notes.ToDictionary(item => item.Key, item => new StageNote(string.Join(Environment.NewLine, item.Value.Select(note => note.Short).Distinct()), string.Join(Environment.NewLine, item.Value.Select(note => note.Text).Distinct())));

        void Note(Guid node, string line, string sentence)
        {
            if (!notes.TryGetValue(node, out var list)) notes[node] = list = [];
            list.Add((line, sentence));
        }

        void Add(GraphSnapshot level)
        {
            foreach (var node in level.Nodes)
            {
                nodes.TryAdd(node.Id, node);
                if (node.ChildGraph is { } child) Add(child);
            }
        }
    }
}
