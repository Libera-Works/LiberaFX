namespace LiberaFx.Converter.Gpu;

/// <summary>A pack folder found beside the node definitions: read, or refused with <paramref name="Error"/>.</summary>
public sealed record FoundNodePack(string File, NodePackFile? Pack, string? Error);

/// <summary>An operator of a pack that is installed and not switched off, with the others its formula may call, or the code that makes it.</summary>
internal sealed record UsableOperator(NodePackOperator Operator, IReadOnlyDictionary<string, NodePackOperator> Pack, NodePackCode? Code);

/// <summary>
/// #323: the project's own node packs: the folders in the node folder that hold <see cref="NodePackFile.FileName"/>, and which of them the
/// project settings switch off. Nothing is read until an operator that is not built-in is asked about, or a list is shown.
/// #325: the DLL of a pack runs only when the caller of <see cref="Use"/> says that the user trusts exactly its content. That must never
/// come from a file of the project.
/// </summary>
public static class ProjectNodePacks
{
    private sealed record State(IReadOnlyCollection<string> Off, IReadOnlySet<(string Pack, string Hash)> Trusted, string? Owner, Lazy<IReadOnlyList<FoundNodePack>> Found)
    {
        // The only place that runs the DLL of a pack.
        public Lazy<IReadOnlyDictionary<string, (NodePackCode? Code, string? Error)>> Codes => field ??= new(() =>
            Used.Where(Trusts).ToDictionary(pack => pack.Id, pack => pack.Assembly!.Load(pack), StringComparer.Ordinal));
        public Lazy<IReadOnlyDictionary<GpuOp, UsableOperator>> Usable => field ??= new(() => Used.SelectMany(pack =>
        {
            var operators = pack.Operators.ToDictionary(item => item.Id, StringComparer.Ordinal);
            var code = Trusts(pack) ? Codes.Value[pack.Id].Code : null;
            return pack.Operators.Where(item => !item.Handler || code is not null).Select(item => new UsableOperator(item, operators, item.Handler ? code : null));
        }).ToDictionary(item => item.Operator.Descriptor.Op));
        public IEnumerable<NodePackFile> Used => Found.Value.Select(item => item.Pack).OfType<NodePackFile>().Where(pack => !Off.Contains(pack.Id));
        public bool Trusts(NodePackFile pack) => pack.Assembly is { } dll && Trusted.Contains((pack.Id, dll.Hash));
        public string? DllError(string pack) => Codes.Value.GetValueOrDefault(pack).Error;
    }
    private static State _state = new([], new HashSet<(string, string)>(), null, new([]));

    /// <summary>The owner of the project whose node folder is in use. A renderer card's name starts with it too (#302, ProjectRenderers).</summary>
    public static string? Owner => Volatile.Read(ref _state).Owner;

    /// <summary>The packs found, in the order of their paths.</summary>
    public static IReadOnlyList<FoundNodePack> Found => Volatile.Read(ref _state).Found.Value;

    /// <summary>Takes the packs as they are on disk now, so a changed operator reaches every effect at its next conversion (U4).</summary>
    /// <param name="folders">The node folders. Only their direct sub-folders are searched.</param>
    /// <param name="off">The ids of the packs the project does not use.</param>
    /// <param name="trusted">#325: the DLLs that the user allows to run, each a pack id with the SHA-256 of a content. Null: no DLL runs.</param>
    /// <returns>Whether something that was read before is different now: results made with it are old.</returns>
    public static bool Use(IEnumerable<string> folders, string? owner, IReadOnlyCollection<string>? off = null, IReadOnlySet<(string Pack, string Hash)>? trusted = null)
    {
        var list = folders.ToArray();
        var before = Volatile.Read(ref _state);
        var now = new State(off ?? [], trusted ?? new HashSet<(string, string)>(), owner, new(() => Read(list, owner)));
        Volatile.Write(ref _state, now);
        // Not read before: nothing was made with the packs, and they are still not read.
        return before.Found.IsValueCreated && !Contents(before).SequenceEqual(Contents(now));
    }

    private static IEnumerable<string> Contents(State state) =>
        state.Found.Value.Where(item => item.Pack is null || !state.Off.Contains(item.Pack.Id)).Select(item => item.Pack is { } pack ? pack.Id + pack.ContentHash + state.Trusts(pack) : item.Error!)
            .Concat(state.Found.Value.Where(item => item.Pack is not null && state.Off.Contains(item.Pack.Id)).Select(item => "off " + item.Pack!.Id));

    /// <summary>The packs of other folders than the ones in use, for example of a project that is not the active one.</summary>
    public static IReadOnlyList<FoundNodePack> Read(IReadOnlyList<string> folders, string? owner)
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

    public static bool IsUsed(string pack) => !Volatile.Read(ref _state).Off.Contains(pack);

    /// <summary>#325: whether the user allows the DLL of this pack to run, with the content it has now.</summary>
    public static bool IsTrusted(NodePackFile pack) => Volatile.Read(ref _state).Trusts(pack);
    /// <summary>Why the trusted DLL of a pack in use does not work; null when it does, or when it may not run.</summary>
    public static string? DllError(string pack) => Volatile.Read(ref _state).DllError(pack);

    /// <summary>What the packs in use are at the moment: another object after every change of them.</summary>
    public static object Current => Volatile.Read(ref _state);

    /// <summary>The operators that can be converted: of the installed packs that are not switched off, without those of a DLL that may not run.</summary>
    public static IEnumerable<NodePackOperator> Usable => Volatile.Read(ref _state).Usable.Value.Values.Select(item => item.Operator);
    internal static UsableOperator? Operator(GpuOp op) => GpuOperatorNames.IsFromPack(op) ? Volatile.Read(ref _state).Usable.Value.GetValueOrDefault(op) : null;
    internal static UsableOperator? Operator(string name) =>
        name.Contains('/') && !name.StartsWith("libera.", StringComparison.Ordinal) ? Volatile.Read(ref _state).Usable.Value.Values.FirstOrDefault(item => item.Operator.Descriptor.FullName == name) : null;

    /// <summary>#328: the operator that a node of the project is (<c>renderNodes</c>), by the node's full name; null when no pack in use names it.</summary>
    public static PackNodeLink? Node(string fullName)
    {
        var state = Volatile.Read(ref _state);
        var links = state.Usable.Value.Values.SelectMany(item => item.Operator.RenderNodes, (item, node) => (Operator: item, Node: node))
            .Where(link => string.Equals(link.Node.Node, fullName, StringComparison.OrdinalIgnoreCase)).ToArray();
        if (links.Length == 0) return null;
        if (links.Length > 1)
            throw new InvalidDataException($"The node '{fullName}' is in \"renderNodes\" of two packs: {string.Join(" and ", links.Select(link => link.Operator.Operator.Descriptor.FullName).Order(StringComparer.Ordinal))}.");
        var name = links[0].Operator.Operator.Descriptor.FullName;
        return new(links[0].Operator, links[0].Node, state.Found.Value.First(item => item.Pack?.Id == name[..name.IndexOf('/')]).File);
    }

    /// <summary>#326: what the project's own interpreter needs. Empty: the shipped one runs everything.</summary>
    public static IReadOnlyList<ProjectShaderPack> Interpreter()
    {
        var state = Volatile.Read(ref _state);
        return NodePackShader.Interpreter(state.Found.Value.Select(item => item.Pack).OfType<NodePackFile>().Where(pack => !state.Off.Contains(pack.Id)));
    }
    /// <summary>What a packet says about a pack whose shader functions it uses.</summary>
    internal static GpuPacketPack PacketPack(string pack, IEnumerable<string> operators)
    {
        var found = Volatile.Read(ref _state).Found.Value.Select(item => item.Pack).First(item => item?.Id == pack)!;
        return new(pack, NodePackShader.Table(operators.Select(id => found.Operators.First(item => item.Id == id)))) { Version = found.Version, Source = found.ShaderSource };
    }

    /// <summary>Why an operator of a pack that is not LIBERA FX's cannot be used.</summary>
    internal static string Problem(string name)
    {
        var pack = name[..name.IndexOf('/')];
        var state = Volatile.Read(ref _state);
        var found = state.Found.Value;
        if (found.FirstOrDefault(item => item.Pack?.Id == pack)?.Pack is { } here)
            return state.Off.Contains(pack) ? $"'{name}' needs node pack '{pack}', which is switched off in the project settings."
                : here.Assembly is { } dll && here.Operators.Any(item => item.Handler && item.Descriptor.FullName == name)
                    ? state.Trusts(here) ? $"'{name}' needs '{dll.Name}' of node pack '{pack}', which cannot be used: {state.DllError(pack)}."
                        : $"'{name}' needs '{dll.Name}' of node pack '{pack}', which is not trusted with its present content. A DLL is a program that runs on this computer; " +
                          $"allow it only when you know where it comes from. Editor: Settings, Node Packs. Command line: --trust-pack {pack}={dll.Hash}"
                : here.Nodes.FirstOrDefault(node => node.Name == name.Replace('/', '.')) is { } file ? $"'{file.Name}' of node pack '{pack}' cannot be used: {file.File} has a mistake, or the effect was opened before the file was there."
                : $"'{name}' is not an operator of pack '{pack}' {here.Version}.";
        // A refused file may be the pack that is missed; its own message says what to repair.
        var refused = string.Concat(found.Where(item => item.Error is not null).Select(item => " " + item.Error));
        return $"'{name}' needs node pack '{pack}', which is not installed.{(refused.Length > 0 ? " A pack was refused:" + refused : "")}";
    }
}
