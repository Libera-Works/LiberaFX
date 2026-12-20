namespace LiberaFx.Converter.Gpu;

/// <summary>A pack folder found beside the node definitions: read, or refused with <paramref name="Error"/>.</summary>
public sealed record FoundNodePack(string File, NodePackFile? Pack, string? Error);

/// <summary>An operator of a pack that is installed and chosen, with the others its formula may call.</summary>
internal sealed record UsableOperator(NodePackOperator Operator, IReadOnlyDictionary<string, NodePackOperator> Pack);

/// <summary>
/// #323: the project's own node packs: the folders in the node folder that hold <see cref="NodePackFile.FileName"/>, and which of them the
/// project settings choose. Nothing is read until an operator that is not built-in is asked about, or a list is shown.
/// </summary>
public static class ProjectNodePacks
{
    private sealed record State(IReadOnlyList<NodePackChoice> Chosen, Lazy<IReadOnlyList<FoundNodePack>> Found,
        Lazy<IReadOnlyDictionary<GpuOp, UsableOperator>> Usable);
    private static State _state = new([], new([]), new(new Dictionary<GpuOp, UsableOperator>()));

    /// <summary>The packs found, in the order of their paths.</summary>
    public static IReadOnlyList<FoundNodePack> Found => Volatile.Read(ref _state).Found.Value;

    /// <summary>Takes the packs as they are on disk now, so a changed operator reaches every effect at its next conversion (U4).</summary>
    /// <param name="folders">The node folders. Only their direct sub-folders are searched.</param>
    /// <returns>Whether something that was read before is different now: results made with it are old.</returns>
    public static bool Use(IEnumerable<string> folders, string? owner, IReadOnlyList<NodePackChoice>? chosen)
    {
        var list = folders.ToArray();
        var packs = chosen ?? [];
        var found = new Lazy<IReadOnlyList<FoundNodePack>>(() => Read(list, owner));
        var before = Volatile.Read(ref _state);
        var now = new State(packs, found, new(() => found.Value.Select(item => item.Pack).OfType<NodePackFile>()
            .Where(pack => packs.Any(choice => choice.Id == pack.Id)).SelectMany(pack =>
            {
                var operators = pack.Operators.ToDictionary(item => item.Id, StringComparer.Ordinal);
                return pack.Operators.Select(item => new UsableOperator(item, operators));
            }).ToDictionary(item => item.Operator.Descriptor.Op)));
        Volatile.Write(ref _state, now);
        // Not read before: nothing was made with the packs, and they are still not read.
        return before.Found.IsValueCreated && !Contents(before).SequenceEqual(Contents(now));
    }

    private static IEnumerable<string> Contents(State state) =>
        state.Found.Value.Where(item => item.Pack is null || state.Chosen.Any(choice => choice.Id == item.Pack.Id)).Select(item => item.Pack is { } pack ? pack.Id + pack.ContentHash : item.Error!)
            .Concat(state.Chosen.Select(choice => choice.Id));

    private static IReadOnlyList<FoundNodePack> Read(IReadOnlyList<string> folders, string? owner)
    {
        var found = new List<FoundNodePack>();
        foreach (var folder in folders)
        {
            string[] files;
            try
            {
                files = [.. Directory.EnumerateDirectories(folder).Select(directory => Path.Combine(directory, NodePackFile.FileName))
                    .Where(File.Exists).Order(StringComparer.Ordinal)];
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { found.Add(new(folder, null, $"{folder}: {ex.Message}")); continue; }
            foreach (var file in files)
                try { found.Add(new(file, NodePackFile.Read(file, owner), null)); }
                catch (Exception ex) when (ex is InvalidDataException) { found.Add(new(file, null, ex.Message)); }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { found.Add(new(file, null, $"{file}: {ex.Message}")); }
        }
        // Two packs with one id: no one can say which is meant.
        foreach (var same in found.Where(item => item.Pack is not null).GroupBy(item => item.Pack!.Id, StringComparer.Ordinal).Where(group => group.Count() > 1).ToArray())
            foreach (var item in same)
                found[found.IndexOf(item)] = item with { Pack = null, Error = $"The pack id '{same.Key}' is in two files: {string.Join(" and ", same.Select(other => other.File))}." };
        return found;
    }

    /// <summary>The operators of the installed and chosen packs.</summary>
    public static IEnumerable<NodePackOperator> Usable => Volatile.Read(ref _state).Usable.Value.Values.Select(item => item.Operator);
    internal static UsableOperator? Operator(GpuOp op) => GpuOperatorNames.IsFromPack(op) ? Volatile.Read(ref _state).Usable.Value.GetValueOrDefault(op) : null;
    internal static UsableOperator? Operator(string name) =>
        name.Contains('/') && !name.StartsWith("libera.", StringComparison.Ordinal) ? Volatile.Read(ref _state).Usable.Value.Values.FirstOrDefault(item => item.Operator.Descriptor.FullName == name) : null;

    /// <summary>Why an operator of a pack that is not LIBERA FX's cannot be used.</summary>
    internal static string Problem(string name)
    {
        var pack = name[..name.IndexOf('/')];
        var state = Volatile.Read(ref _state);
        var found = state.Found.Value;
        if (found.FirstOrDefault(item => item.Pack?.Id == pack)?.Pack is { } here)
            return state.Chosen.All(choice => choice.Id != pack) ? $"'{name}' needs node pack '{pack}', which is switched off in the project settings."
                : $"'{name}' is not an operator of pack '{pack}' {here.Version}.";
        // A refused file may be the pack that is missed; its own message says what to repair.
        var refused = string.Concat(found.Where(item => item.Error is not null).Select(item => " " + item.Error));
        return $"'{name}' needs node pack '{pack}', which is not installed.{(refused.Length > 0 ? " A pack was refused:" + refused : "")}";
    }
}
