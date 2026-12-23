using System.Text.Json;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Models.Graph;

/// <summary>
/// #416 (docs/design/game-seed.md §6): two particle systems with the same Seed draw the same numbers. A system that comes into an
/// effect keeps its number when no other system there has it, else it gets the smallest free one.
/// </summary>
public static class SystemSeedNumbers
{
    private const string kSeed = "seed";
    private const uint kFirst = 1; // the Seed of a new system

    public static bool IsSystem(GraphNodeKind kind) => CpuParticleSchema.IsContainer(kind) || GpuParticleEditorService.IsGpu(kind) && !GpuParticleEditorService.IsFluid(kind);

    /// <summary>The numbers of every system of the effect, those in groups and Effect nodes included.</summary>
    public static HashSet<uint> Used(GraphSnapshot root)
    {
        var used = new HashSet<uint>();
        void Add(GraphSnapshot graph)
        {
            foreach (var node in graph.Nodes)
                if (IsSystem(node.Kind)) used.Add(Read(node.Parameters, node.Id, node.Kind));
                else if (node.ChildGraph is { } child) Add(child);
        }
        Add(root);
        return used;
    }

    public static uint Free(uint number, IReadOnlySet<uint> used)
    {
        if (!used.Contains(number)) return number;
        var free = kFirst;
        while (used.Contains(free)) free++;
        return free;
    }

    public static uint Read(IReadOnlyList<NodeParameterSnapshot>? parameters, Guid id, GraphNodeKind kind) =>
        GpuParticleEditorService.IsGpu(kind) ? GpuParticleEditorService.ReadState(parameters, id, kind).Program.Seed ?? kFirst
            : parameters?.FirstOrDefault(parameter => parameter.Id == kSeed)?.Value is { ValueKind: JsonValueKind.Number } value &&
                value.GetDouble() is >= 0 and <= uint.MaxValue and var number ? (uint)number : kFirst;

    public static IReadOnlyList<NodeParameterSnapshot> With(IReadOnlyList<NodeParameterSnapshot>? parameters, Guid id, GraphNodeKind kind, uint number)
    {
        if (!GpuParticleEditorService.IsGpu(kind))
            return [.. (parameters ?? []).Where(parameter => parameter.Id != kSeed), new(kSeed, "float", JsonSerializer.SerializeToElement((double)number))];
        var state = GpuParticleEditorService.ReadState(parameters, id, kind);
        var node = new GraphNodeSnapshot(id, kind, "", 0, 0, "", default, Parameters: parameters);
        return GpuParticleEditorService.WithState(node, state with { Program = state.Program with { Seed = number == kFirst ? null : number } }).Parameters!;
    }
}
