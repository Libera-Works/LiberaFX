using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Gpu;

public sealed partial record GpuRootLifetime
{
    private const int MostRemembered = 256;
    private static readonly Dictionary<Guid, (string Program, GraphSnapshot? Groups, object Packs, double Seconds)> Remembered = [];

    /// <summary>How many programs <see cref="InEditor"/> has worked out (for tests).</summary>
    internal static int WorkedOut { get; private set; }

    /// <summary>
    /// The same for the hints of an open graph, which may be unfinished: never throws, a program that cannot be worked out has
    /// no known lifetime. Asked on every edit, so a program is worked out again only when it (or the project's node packs) changed.
    /// </summary>
    public static GpuRootLifetime? InEditor(GraphSnapshot scope, GraphSnapshot? document = null)
    {
        // #562: Particle cards that run on the GPU are GPU particles here too.
        scope = LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(scope);
        document = document is null ? null : LiberaFx.Converter.Cpu.RunsOnLowering.InEditor(document);
        try { return Of(scope, document, LifeInEditor); }
        // What belongs to no single program, such as an event source that is not finished: nothing is known.
        catch (Exception error) when (error is not OutOfMemoryException)
        {
            return new(0, [.. GpuProgramDeliveryService.Containers(scope).Select(node =>
                new Program(node.Id, node.Name, GpuParticleEditorService.IsFluid(node.Kind)))], 0, false);
        }
    }

    private static double LifeInEditor(GraphNodeSnapshot node)
    {
        if (GpuParticleEditorService.IsFluid(node.Kind)) return GpuLifetimeBound.Unknown;
        // The program alone: moving a node of its graph changes the state, but not this.
        var state = node.Parameters?.FirstOrDefault(item => item.Id == GpuParticleEditorService.ParameterId)?.Value;
        var text = state is { ValueKind: JsonValueKind.Object } value && value.TryGetProperty("program", out var program) ? program.GetRawText() : "";
        // #360: with the groups whose cards are in its kernels.
        var inside = node.ChildGraph?.Nodes.Where(item => item.Kind == GraphNodeKind.GraphGroup).ToArray() ?? [];
        var groups = inside.Length == 0 ? null : GraphSnapshot.WithoutArrangement(new(inside, []));
        var packs = ProjectNodePacks.Current;
        lock (Remembered)
        {
            if (Remembered.TryGetValue(node.Id, out var known) && ReferenceEquals(known.Packs, packs) && known.Program == text &&
                (known.Groups is null ? groups is null : groups is not null && GraphSnapshot.ContentEquals(known.Groups, groups))) return known.Seconds;
            double seconds;
            try { seconds = GpuLifetimeBound.Of(GpuKernelGroups.Expand(GpuParticleEditorService.ReadState(node), node.ChildGraph).Program); }
            catch (Exception error) when (error is not OutOfMemoryException) { seconds = GpuLifetimeBound.Unknown; }
            WorkedOut++;
            if (Remembered.Count >= MostRemembered) Remembered.Clear();
            Remembered[node.Id] = (text, groups, packs, seconds);
            return seconds;
        }
    }
}
