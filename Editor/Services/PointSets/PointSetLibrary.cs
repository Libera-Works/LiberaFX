using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using LiberaFx.Models;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Converter.Cpu;

namespace LiberaFx.Services.PointSets;

/// <summary>
/// #215: a Point Set library asset (<c>&lt;id&gt;.lfxpoints</c>): an Attribute-graph fragment whose Point Set Outputs are
/// the asset's Point Sets. Readers name one as <c>&lt;Asset&gt;/&lt;Output&gt;</c>.
/// </summary>
public sealed record PointSetLibraryAsset(int FormatVersion, Guid Id, string Name, long Revision, bool Locked, GraphSnapshot Graph)
    : ILibraryAsset
{
    /// <summary>The asset's Point Set Output names, in graph order.</summary>
    public IReadOnlyList<string> Outputs => Graph.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind)
        .Select(PointSetTable.OutputName).ToArray();
}

/// <summary>#215: what an External Points card with From = Library reads (its embedded copy is <c>libraryGraph</c>).</summary>
public sealed record PointSetLibraryLink(Guid Id, string Name, string Output, long Revision, bool Soft)
{
    /// <summary>The asset-rooted name, <c>&lt;Asset&gt;/&lt;Output&gt;</c>.</summary>
    public string SharedName => $"{Name}/{Output}";
}

/// <summary>#215: the Point Set that a library set compiles to (PointSetDefinition.Library). Output is the library's
/// Point Set Output it reads (#244: a soft slot names it; a bound .lfxpts file must hold the same output).</summary>
public sealed record PointSetLibraryUse(Guid Id, string Name, long Revision, bool Soft, string Output);

/// <summary>
/// #215 (docs/design/shared-libraries.md §5.2/§5.3/§6): Point Set libraries. An External Points card with From = Library
/// holds the link and an embedded copy of the asset's graph, like a linked Graph Group; compilation refreshes the copy
/// from the latest revision (unless the embedded copies are used) and lowers the card into the library's nodes, so the
/// set compiles like any Point Set. Its table source goes into the package's library block (stored once).
/// </summary>
public static class PointSetLibrary
{
    public const string FileExtension = ".lfxpoints";
    public const string SourceValue = "library";
    public const string LibraryParameter = "library", NameParameter = "libraryName", OutputParameter = "libraryOutput",
        LoadParameter = "libraryLoad", RevisionParameter = "libraryRevision", GraphParameter = "libraryGraph";
    // Set by Lower on the nodes it copies from a library: "<id:D>|<revision>|<hard|soft>|<escaped output>|<asset name>".
    internal const string MarkerParameter = "$pointSetLibrary";
    public const int MaximumOutputs = 64;
    private const int MaximumNameLength = 200;
    private static readonly JsonSerializerOptions GraphOptions = new() { Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } };

    // Sources a library may not hold: they depend on the instance (its particles, the game's slots, a skinned pose).
    private static readonly HashSet<string> InstanceKinds = new(StringComparer.Ordinal)
    {
        PointSetTable.ParticlesKind, PointSetTable.EventsKind, PointSetTable.TopologyKind, PointSetTable.SkeletalMeshKind,
        PointSetTable.EngineSplineKind, PointSetTable.ExternalPointsKind, PointSetConstraintCompilation.Kind,
        PointSetConstraintCompilation.ShapeKind
    };

    public static LibraryAssetStore<PointSetLibraryAsset> Store(string directory) =>
        new(directory, FileExtension, Validate, (asset, revision, locked) => asset with
        {
            FormatVersion = FormatVersions.LibraryAsset, Revision = revision, Locked = locked
        });

    public static PointSetLibraryAsset New(string name, GraphSnapshot graph) =>
        new(FormatVersions.LibraryAsset, Guid.NewGuid(), name.Trim(), 1, false, graph);

    public static void Validate(PointSetLibraryAsset asset)
    {
        if (asset.FormatVersion != FormatVersions.LibraryAsset || asset.Id == Guid.Empty || asset.Revision < 1)
            throw new InvalidDataException("Invalid Point Set library asset: it needs an ID and a revision.");
        ValidateName(asset.Name, "The Point Set library");
        ValidateGraph(asset.Graph);
    }

    private static void ValidateName(string name, string what)
    {
        if (string.IsNullOrWhiteSpace(name) || name.Trim() != name || name.Length > MaximumNameLength || name.Contains('/'))
            throw new InvalidDataException($"{what} needs a name of 1 to {MaximumNameLength} characters without '/' or outer spaces.");
    }

    /// <summary>The fragment rules: 1 to 64 uniquely named Point Set Outputs, each with a source; no instance-dependent sources.</summary>
    public static void ValidateGraph(GraphSnapshot graph)
    {
        if (graph.Nodes.FirstOrDefault(node => InstanceKinds.Contains(node.Kind.Value)) is { } bad)
            throw new InvalidDataException($"'{bad.Name}': a Point Set library holds sets every effect builds the same way (Procedural Model, Procedural Spline, Point File, Engine Mesh, and a Text as curves). Particles, topologies, game slots, skinned meshes and constraints stay in the effect.");
        if (graph.Nodes.FirstOrDefault(node =>
                node.ChildGraph is not null && !CardGraph.IsOwner(node.Kind) || GraphLayers.IsHidden(node.Kind)) is { } nested)
            throw new InvalidDataException($"'{nested.Name}': a Point Set library holds Attribute-graph cards only.");
        var outputs = graph.Nodes.Where(node => node.Kind.Value == PointSetTable.OutputKind).ToArray();
        if (outputs.Length is 0 or > MaximumOutputs)
            throw new InvalidDataException($"A Point Set library holds 1 to {MaximumOutputs} Point Set Outputs.");
        var names = new HashSet<string>(StringComparer.Ordinal);
        foreach (var output in outputs)
        {
            var name = PointSetTable.OutputName(output);
            ValidateName(name, "A Point Set Output of a library");
            if (!names.Add(name)) throw new InvalidDataException($"Two Point Set Outputs of the library are named '{name}'.");
            if (PointSetTable.Source(graph, output.Id) is null)
                throw new InvalidDataException($"Point Set '{name}' of the library has no source.");
        }
    }

    // ---- the link on an External Points card ----

    public static bool IsLibrary(GraphNodeSnapshot node) =>
        node.Kind.Value == PointSetTable.ExternalPointsKind && Text(node, "source") == SourceValue;

    public static PointSetLibraryLink? ReadLink(GraphNodeSnapshot node)
    {
        if (!IsLibrary(node)) return null;
        if (!Guid.TryParse(Text(node, LibraryParameter), out var id) || id == Guid.Empty)
            throw new InvalidDataException($"'{node.Name}': choose a Point Set library.");
        var output = Text(node, OutputParameter).Trim();
        if (output.Length == 0) throw new InvalidDataException($"'{node.Name}': choose the library's Point Set.");
        _ = long.TryParse(Text(node, RevisionParameter), out var revision);
        return new(id, Text(node, NameParameter).Trim(), output, revision, Text(node, LoadParameter) == "soft");
    }

    /// <summary>The card's embedded copy of the asset's graph, or null when it has none yet.</summary>
    public static GraphSnapshot? EmbeddedGraph(GraphNodeSnapshot node) =>
        Text(node, GraphParameter) is { Length: > 0 } json ? JsonSerializer.Deserialize<GraphSnapshot>(json, GraphOptions) : null;

    /// <summary>An External Points card reading <paramref name="output"/> of <paramref name="asset"/> (its copy included).</summary>
    public static GraphNodeSnapshot WithLink(GraphNodeSnapshot node, PointSetLibraryAsset asset, string output, bool soft)
    {
        if (!asset.Outputs.Contains(output, StringComparer.Ordinal))
            throw new InvalidDataException($"The Point Set library '{asset.Name}' has no Point Set '{output}'.");
        return WithParameters(node, ("source", SourceValue), (LibraryParameter, asset.Id.ToString("D")), (NameParameter, asset.Name),
            (OutputParameter, output), (LoadParameter, soft ? "soft" : "hard"),
            (RevisionParameter, asset.Revision.ToString(System.Globalization.CultureInfo.InvariantCulture)),
            (GraphParameter, JsonSerializer.Serialize(asset.Graph, GraphOptions)));
    }

    /// <summary>The card back on This effect's slot, without the link and its copy.</summary>
    public static GraphNodeSnapshot WithoutLink(GraphNodeSnapshot node) =>
        node with
        {
            Parameters = (node.Parameters ?? []).Where(p => p.Id is not (LibraryParameter or NameParameter or OutputParameter or
                    LoadParameter or RevisionParameter or GraphParameter or "source"))
                .Append(new NodeParameterSnapshot("source", "string", JsonSerializer.SerializeToElement("slot"))).ToArray()
        };

    private static GraphNodeSnapshot WithParameters(GraphNodeSnapshot node, params (string Id, string Value)[] values) =>
        node with
        {
            Parameters = (node.Parameters ?? []).Where(p => values.All(value => value.Id != p.Id))
                .Concat(values.Select(value => new NodeParameterSnapshot(value.Id, "string", JsonSerializer.SerializeToElement(value.Value))))
                .ToArray()
        };

    /// <summary>A library-reading card and where it is (not inside child graphs).</summary>
    public sealed record Reference(Guid NodeId, PointSetLibraryLink Link);

    public static IEnumerable<Reference> References(GraphSnapshot graph)
    {
        foreach (var node in graph.Nodes)
            if (IsLibrary(node) && Guid.TryParse(Text(node, LibraryParameter), out var id) && id != Guid.Empty)
                yield return new(node.Id, ReadLink(node)!);
    }

    /// <summary>
    /// Compile-time resolution (shared-libraries.md §1.2): every library-reading card at any depth gets the latest
    /// revision as its copy. <paramref name="load"/> throws when a build needs the asset; null keeps the copy.
    /// </summary>
    public static GraphSnapshot Resolve(GraphSnapshot graph, Func<Guid, PointSetLibraryAsset?> load)
    {
        var changed = false;
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes)
        {
            var result = node;
            if (node.ChildGraph is { } child)
            {
                var resolved = Resolve(child, load);
                if (!ReferenceEquals(resolved, child)) result = result with { ChildGraph = resolved };
            }
            if (IsLibrary(result) && ReadLink(result) is { } link && load(link.Id) is { } asset)
                result = WithLink(result, asset, link.Output, link.Soft);
            changed |= !ReferenceEquals(result, node);
            nodes.Add(result);
        }
        return changed ? graph with { Nodes = nodes.AsReadOnly() } : graph;
    }

    /// <summary>A loader over library folders (the first that has the asset); throws when none has it.</summary>
    public static Func<Guid, PointSetLibraryAsset?> Loader(IEnumerable<string> directories)
    {
        var stores = directories.Where(directory => !string.IsNullOrWhiteSpace(directory))
            .Select(directory => Store(Path.GetFullPath(directory))).ToArray();
        var cache = new Dictionary<Guid, PointSetLibraryAsset>();
        return id =>
        {
            if (cache.TryGetValue(id, out var found)) return found;
            foreach (var store in stores)
                if (store.Exists(id)) return cache[id] = store.Load(id);
            throw new InvalidDataException($"Point Set library asset {id} was not found. Set the library folder, or use the embedded copies.");
        };
    }

    // ---- lowering ----

    /// <summary>
    /// Replaces every library-reading External Points card (at any depth) with a copy of the nodes upstream of the
    /// library's Point Set Output, wired where the card was. The copies carry a marker PointSetTable reads.
    /// </summary>
    public static GraphSnapshot Lower(GraphSnapshot graph)
    {
        var changed = false;
        var nodes = new List<GraphNodeSnapshot>(graph.Nodes.Count);
        foreach (var node in graph.Nodes)
        {
            if (node.ChildGraph is { } child && Lower(child) is var lowered && !ReferenceEquals(lowered, child))
            {
                nodes.Add(node with { ChildGraph = lowered });
                changed = true;
            }
            else nodes.Add(node);
        }
        var result = changed ? graph with { Nodes = nodes.AsReadOnly() } : graph;
        foreach (var card in result.Nodes.Where(IsLibrary).ToArray()) result = LowerCard(result, card);
        return result;
    }

    private static GraphSnapshot LowerCard(GraphSnapshot graph, GraphNodeSnapshot card)
    {
        var link = ReadLink(card)!;
        var fragment = EmbeddedGraph(card)
            ?? throw new InvalidDataException($"'{card.Name}': the Point Set library '{link.Name}' has no copy here. Choose the library again.");
        ValidateGraph(fragment);
        var output = fragment.Nodes.FirstOrDefault(node => node.Kind.Value == PointSetTable.OutputKind && PointSetTable.OutputName(node) == link.Output)
            ?? throw new InvalidDataException($"'{card.Name}': the Point Set library '{link.Name}' has no Point Set '{link.Output}'.");
        var head = fragment.Connections.First(edge => edge.TargetNodeId == output.Id && edge.TargetPortId == "model");
        var upstream = new HashSet<Guid>();
        var pending = new Stack<Guid>([head.SourceNodeId]);
        while (pending.Count > 0)
        {
            var id = pending.Pop();
            if (!upstream.Add(id)) continue;
            foreach (var edge in fragment.Connections.Where(edge => edge.TargetNodeId == id)) pending.Push(edge.SourceNodeId);
        }
        Guid Map(Guid id) => DerivedId(card.Id, id);
        var marker = new NodeParameterSnapshot(MarkerParameter, "string", JsonSerializer.SerializeToElement(
            $"{link.Id:D}|{link.Revision.ToString(System.Globalization.CultureInfo.InvariantCulture)}|{(link.Soft ? "soft" : "hard")}|" +
            $"{Uri.EscapeDataString(link.Output)}|{link.Name}"));
        var copies = fragment.Nodes.Where(node => upstream.Contains(node.Id)).Select(node => node with
        {
            Id = Map(node.Id),
            Parameters = (node.Parameters ?? []).Where(p => p.Id != MarkerParameter).Append(marker).ToArray()
        });
        var inner = fragment.Connections.Where(edge => upstream.Contains(edge.TargetNodeId) && upstream.Contains(edge.SourceNodeId))
            .Select(edge => edge with { SourceNodeId = Map(edge.SourceNodeId), TargetNodeId = Map(edge.TargetNodeId) });
        var outer = graph.Connections.Where(edge => edge.TargetNodeId != card.Id).Select(edge => edge.SourceNodeId == card.Id
            ? edge with { SourceNodeId = Map(head.SourceNodeId), SourcePortId = head.SourcePortId }
            : edge);
        return graph with
        {
            Nodes = graph.Nodes.Where(node => node.Id != card.Id).Concat(copies).ToArray(),
            Connections = outer.Concat(inner).ToArray()
        };
    }

    // A stable id for a library node copied under a card (the same build gives the same ids).
    private static Guid DerivedId(Guid card, Guid node)
    {
        Span<byte> bytes = stackalloc byte[32];
        card.TryWriteBytes(bytes);
        node.TryWriteBytes(bytes[16..]);
        return new Guid(SHA256.HashData(bytes)[..16]);
    }

    /// <summary>The library a lowered source node came from, or null.</summary>
    public static PointSetLibraryUse? Use(GraphNodeSnapshot node)
    {
        if (Text(node, MarkerParameter) is not { Length: > 0 } text) return null;
        var parts = text.Split('|', 5);
        return parts.Length == 5 && Guid.TryParse(parts[0], out var id) && long.TryParse(parts[1], out var revision)
            ? new(id, parts[4], revision, parts[2] == "soft", Uri.UnescapeDataString(parts[3]))
            : throw new InvalidDataException("Invalid Point Set library marker.");
    }

    private static string Text(GraphNodeSnapshot node, string id) =>
        node.Parameters?.FirstOrDefault(p => p.Id == id)?.Value is { ValueKind: JsonValueKind.String } value ? value.GetString() ?? "" : "";

    // ---- Save as Point Set library ----

    /// <summary>
    /// A new asset from a Point Set Output of an Attribute graph: the output and every node upstream of it (fresh ids).
    /// The asset's output keeps the output's Point Set name.
    /// </summary>
    public static PointSetLibraryAsset FromOutput(GraphSnapshot attributeGraph, Guid outputId, string assetName)
    {
        var output = attributeGraph.Nodes.FirstOrDefault(node => node.Id == outputId && node.Kind.Value == PointSetTable.OutputKind)
            ?? throw new InvalidDataException("Select a Point Set Output.");
        var keep = new HashSet<Guid>();
        var pending = new Stack<Guid>([outputId]);
        while (pending.Count > 0)
        {
            var id = pending.Pop();
            if (!keep.Add(id)) continue;
            foreach (var edge in attributeGraph.Connections.Where(edge => edge.TargetNodeId == id)) pending.Push(edge.SourceNodeId);
        }
        var ids = keep.ToDictionary(id => id, _ => Guid.NewGuid());
        var graph = new GraphSnapshot(
            attributeGraph.Nodes.Where(node => keep.Contains(node.Id)).Select(node => node with
            {
                Id = ids[node.Id],
                Parameters = node.Id == outputId
                    ? (node.Parameters ?? []).Where(p => p.Id is not ("useFrozen" or "frozenData")).ToArray()
                    : node.Parameters
            }).ToArray(),
            attributeGraph.Connections.Where(edge => keep.Contains(edge.TargetNodeId) && keep.Contains(edge.SourceNodeId))
                .Select(edge => edge with { SourceNodeId = ids[edge.SourceNodeId], TargetNodeId = ids[edge.TargetNodeId] }).ToArray());
        var asset = New(assetName, graph);
        Validate(asset);
        // A build refuses them too; whoever saves should hear it before a second effect uses the library.
        foreach (var node in graph.Nodes)
            if (BakedPointSources.Find(node.Kind.Value) is { } source)
                RefuseOwnAttributes(PointSetTable.OutputName(output), source.Points(node, PointSetTable.OutputName(output)));
        return asset;
    }

    /// <summary>A library is stored once for all its readers, and each of them gives the columns of points other numbers.</summary>
    internal static void RefuseOwnAttributes(string set, BakedPoints points)
    {
        if (points.Columns.Count != 0)
            throw new InvalidDataException($"Point Set '{set}': a Point Set library cannot hold points with attributes of their own yet " +
                $"({string.Join(", ", points.Columns.Select(column => column.Name))}). Keep the card in the effect; a Text can be in a library when its Points are Curves.");
    }

    // ---- the soft library file (.lfxpts, #244) ----

    public const string ContainerExtension = ".lfxpts";
    private static readonly byte[] ContainerSignature = "LFPT"u8.ToArray();
    public const byte ContainerKindPointSet = 2;
    private const int MaximumContainerName = 1024;

    /// <summary>
    /// A soft Point Set library output as its own file (shared-libraries.md §5.3): "LFPT", u32 format version 1, 16-byte
    /// library id, u32 + UTF-8 library name, u32 + UTF-8 output name, u8 kind 2, u8[3] 0, u64 revision, the attribute
    /// columns the output gives (<see cref="PointSetLibraryColumns"/>: the built-in columns its source stores, then
    /// <paramref name="userColumns"/>), u32 + payload (the Point Set table source of that output).
    /// </summary>
    public static byte[] WriteContainer(Guid id, string name, string output, long revision, byte[] payload,
        IReadOnlyList<PointAttributeColumns.Column>? userColumns = null)
    {
        var columns = PointSetLibraryColumns.Of(payload, userColumns);
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, Encoding.UTF8, true))
        {
            writer.Write(ContainerSignature);
            writer.Write((uint)FormatVersions.LibraryAsset);
            writer.Write(id.ToByteArray(bigEndian: true));
            WriteContainerName(writer, name);
            WriteContainerName(writer, output);
            writer.Write(ContainerKindPointSet);
            writer.Write((byte)0);
            writer.Write((byte)0);
            writer.Write((byte)0);
            writer.Write((ulong)revision);
            PointSetLibraryColumns.Write(writer, columns);
            writer.Write((uint)payload.Length);
            writer.Write(payload);
        }
        return stream.ToArray();
    }

    /// <summary>#244: the .lfxpts file of a compiled soft library output (its id, name, revision and user columns).</summary>
    public static byte[] WriteContainer(PointSetLibraryPayload item) =>
        WriteContainer(item.Id, item.Name, item.Output, item.Revision, item.Payload,
            item.Columns.Where(column => !PointAttributeColumns.IsBuiltIn(column.Name)).ToArray());

    private static void WriteContainerName(BinaryWriter writer, string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text);
        if (bytes.Length is 0 or > MaximumContainerName) throw new InvalidDataException("A library or output name is 1 to 1024 bytes.");
        writer.Write((uint)bytes.Length);
        writer.Write(bytes);
    }

    public sealed record Container(Guid Id, string Name, string Output, long Revision, byte[] Payload)
    {
        /// <summary>The attribute columns the output gives (built-in, then user).</summary>
        public IReadOnlyList<PointAttributeColumns.Column> Columns { get; init; } = [];
        /// <summary>1: points (a mesh, lines or frozen points), 2: a curve (a Procedural Spline).</summary>
        public byte PointKind => Payload.Length > 0 && Payload[0] == 5 ? (byte)2 : (byte)1;
    }

    public static Container ReadContainer(byte[] bytes)
    {
        using var reader = new BinaryReader(new MemoryStream(bytes), Encoding.UTF8);
        try
        {
            if (!reader.ReadBytes(4).AsSpan().SequenceEqual(ContainerSignature) || reader.ReadUInt32() != FormatVersions.LibraryAsset)
                throw new InvalidDataException("Not a LIBERA FX Point Set library file (.lfxpts).");
            var id = new Guid(reader.ReadBytes(16), bigEndian: true);
            var name = ReadContainerName(reader);
            var output = ReadContainerName(reader);
            if (reader.ReadByte() != ContainerKindPointSet || reader.ReadByte() != 0 || reader.ReadByte() != 0 || reader.ReadByte() != 0)
                throw new InvalidDataException("Unknown library file kind.");
            var revision = reader.ReadUInt64();
            var columns = PointSetLibraryColumns.Read(reader);
            var length = reader.ReadUInt32();
            if (length is 0 or > 64 * 1024 * 1024 || reader.BaseStream.Length - reader.BaseStream.Position != length)
                throw new InvalidDataException("Invalid library file payload.");
            return new(id, name, output, (long)revision, reader.ReadBytes((int)length)) { Columns = columns };
        }
        catch (EndOfStreamException)
        {
            throw new InvalidDataException("Truncated library file.");
        }
    }

    private static string ReadContainerName(BinaryReader reader)
    {
        var length = reader.ReadUInt32();
        if (length is 0 or > MaximumContainerName) throw new InvalidDataException("Invalid library file name.");
        return Encoding.UTF8.GetString(reader.ReadBytes((int)length));
    }

    /// <summary>
    /// #244: the file name a library output gets in an engine's library folder, <c>&lt;Library&gt;.&lt;Output&gt;.&lt;id&gt;.lfxpts</c>
    /// (id = the library asset id, 32 hex digits). A .lfxbundle import reuses the file of that name when it is there.
    /// </summary>
    public static string EngineFileName(Guid id, string name, string output) =>
        SafeFileName(name, "PointSetLibrary") + "." + SafeFileName(output, "Points") + "." + id.ToString("N") + ContainerExtension;

    public static string SafeFileName(string name, string fallback)
    {
        var safe = string.Concat(name.Select(c => char.IsLetterOrDigit(c) || c is '-' or '_' ? c : '_'));
        return safe.Length == 0 ? fallback : safe;
    }
}
