namespace LiberaFx.Converter.Gpu;

/// <summary>
/// #347 Named Emit Events (docs/design/event-points.md §8.2): an instruction holds the place of its name in the sorted list of its
/// particle system, and an Event Points set the mask of the places that it reads. The same for CPU particles (Cpu.EventNames).
/// </summary>
public static class GpuEventNames
{
    public const int Maximum = 8; // Core kLbMaxEventNames; the empty name is one of them
    public const byte Any = 255;  // Core kLbAnyEventName

    /// <summary>The names in a program, sorted; an Emit Event without a name gives the empty one.</summary>
    public static IReadOnlyList<string> Of(GpuProgram program) => [.. new SortedSet<string>(program.Kernels.SelectMany(kernel => kernel.Nodes)
        .Where(node => node.Op == GpuOp.EmitEvent).Select(node => node.Resource?.Trim() ?? ""), StringComparer.Ordinal)];

    /// <summary>The names of a system that is compiled now; more than a mask can hold are refused.</summary>
    public static IReadOnlyList<string> Checked(IReadOnlyList<string> names, string system) => names.Count <= Maximum ? names
        : throw new InvalidDataException($"The Emit Events of '{system}' have {names.Count} names ({string.Join(", ", names.Select(Shown))}). A particle system has at most {Maximum}.");

    public static int NumberOf(IReadOnlyList<string> names, string name)
    {
        for (var index = 0; index < names.Count; ++index)
            if (names[index] == name) return index;
        throw new InvalidOperationException($"The event name '{name}' is not in the list of its particle system.");
    }

    /// <summary>The mask of the events that a set reads: all of them when it names none.</summary>
    public static byte Mask(IReadOnlyList<string> names, string? wanted, string set, string system)
    {
        if (string.IsNullOrEmpty(wanted)) return Any;
        if (names.Contains(wanted, StringComparer.Ordinal)) return (byte)(1 << NumberOf(names, wanted));
        var others = names.Where(name => name.Length > 0).Select(Shown).ToArray();
        throw new InvalidDataException($"Point Set '{set}' reads the event '{wanted}', which no Emit Event of '{system}' fires. " +
            (others.Length == 0 ? $"Write '{wanted}' into Event name of an Emit Event there." : $"Its events are: {string.Join(", ", others)}."));
    }

    private static string Shown(string name) => name.Length == 0 ? "(no name)" : $"'{name}'";
}
