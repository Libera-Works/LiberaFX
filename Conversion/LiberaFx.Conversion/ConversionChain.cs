using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;

namespace LiberaFx.Conversion;

/// <summary>
/// #564: runs the steps that a file is missing, one after the other, through all its graphs. It works in memory; the normal reader gets
/// the result. The promises to a step and to the author: docs/design/file-conversion.md.
/// </summary>
public sealed class ConversionChain(IReadOnlyList<IConversionStep> numbered, IReadOnlyList<IConversionStep> practice)
{
    internal static readonly JsonDocumentOptions Reading = new() { MaxDepth = 256 };
    internal static readonly JsonSerializerOptions Writing = new() { MaxDepth = 256, Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };

    /// <summary>The chain of this version of LIBERA FX.</summary>
    public static ConversionChain Default { get; } = new(ConversionSteps.Numbered, ConversionSteps.Practice);

    /// <summary>The version that the chain ends with.</summary>
    public int CurrentVersion => numbered.Count + 1;

    /// <summary>A <c>.lfxproj</c> or <c>.lfxgroup</c>. The Undo history of a project is not looked at here.</summary>
    /// <exception cref="InvalidDataException">No such file, or one from a newer version.</exception>
    public ConvertedFile Convert(ReadOnlyMemory<byte> file)
    {
        try
        {
            if (JsonNode.Parse(file.Span, null, Reading) is not JsonObject document) throw new InvalidDataException("The file has no graph.");
            if (document["FormatVersion"] is not JsonValue number || !number.TryGetValue<int>(out var version))
                throw new InvalidDataException("The file does not say its version.");
            var result = ConvertGraph(document["Graph"] as JsonObject ?? document, version);
            // A new number alone is a change, too: the reader takes only today's.
            if (!result.Changed && version == CurrentVersion) return new(file, version, result);
            document["FormatVersion"] = CurrentVersion;
            return new(JsonSerializer.SerializeToUtf8Bytes(document, Writing), version, result with { Changed = true });
        }
        catch (Exception ex) when (ex is JsonException or ArgumentException) // ArgumentException: a name that is there twice
        {
            throw new InvalidDataException("The file cannot be read: " + ex.Message, ex);
        }
    }

    /// <summary>One graph with everything inside, in place: also a state of an Undo history, or a graph from the clipboard.</summary>
    public ConversionResult ConvertGraph(JsonObject graph, int version)
    {
        CheckVersion(version);
        var run = new Run(this);
        run.Remember(RawGraph.Nodes(graph));
        var changed = false;
        foreach (var (step, from) in StepsFrom(version)) changed |= run.Level(step, from, graph, null, "");
        // After the steps: the nodes around a sealed card are in today's form then.
        changed |= run.TryAgain(graph, null, "");
        return new(changed, run.Notes);
    }

    /// <summary>False when no file can need this chain: then there is nothing to parse.</summary>
    public bool HasSteps => numbered.Count + practice.Count > 0;

    internal bool HasPractice => practice.Count > 0;

    // A sealed card counts, too: it may open now.
    internal bool IsPracticeForm(JsonObject node) => SealedNode.Is(node) || practice.Any(step => Run.IsOldForm(step, node));

    internal void CheckVersion(int version)
    {
        if (version > CurrentVersion) throw new InvalidDataException($"The file was made with a newer version of LIBERA FX (format {version}; this one reads up to {CurrentVersion}).");
        if (version < 1) throw new InvalidDataException($"There is no format version {version}.");
    }

    private IEnumerable<(IConversionStep Step, int From)> StepsFrom(int version) =>
        numbered.Select((step, index) => (step, index + 1)).Skip(version - 1).Concat(practice.Select(step => (step, CurrentVersion)));

    private sealed class Run(ConversionChain chain)
    {
        // The sealed cards that were in the file. The ones made in this run are not tried again.
        private readonly HashSet<Guid> _cards = [];

        public List<ConversionNote> Notes { get; } = [];

        public void Remember(IEnumerable<JsonObject> nodes) => _cards.UnionWith(nodes.SelectMany(RawGraph.AllNodes).Where(SealedNode.Is).Select(RawGraph.Id));

        /// <summary>Inner graphs first. What a step makes is not visited again by the same step.</summary>
        public bool Level(IConversionStep step, int from, JsonObject graph, JsonObject? owner, string path) =>
            Convert(step, from, graph, owner, path, RawGraph.Nodes(graph));

        private bool Convert(IConversionStep step, int from, JsonObject graph, JsonObject? owner, string path, JsonObject[] nodes)
        {
            var changed = false;
            var old = new List<(Guid Id, JsonObject? Before, int Notes)>();
            foreach (var node in nodes)
            {
                if (SealedNode.Is(node)) continue;
                var id = RawGraph.Id(node);
                var isOld = IsOldForm(step, node);
                var before = isOld ? node.DeepClone().AsObject() : null; // with its inner graphs as they are now
                var notes = Notes.Count;
                if (node["ChildGraph"] is JsonObject child) changed |= Level(step, from, child, node, Path(path, node));
                if (RawGraph.LibraryCopy(node) is { } library && Level(step, from, library, null, Path(path, node)))
                {
                    RawGraph.SetLibraryCopy(node, library);
                    changed = true;
                }
                if (isOld) old.Add((id, before, notes));
            }
            if (old.Count == 0) return changed;
            // When a node cannot be converted, the level goes back to this copy, with a card for the node, and the nodes since then are
            // converted again: so nothing of the attempt is left. The next copy is made behind them, so each node is converted twice at most.
            var (start, startNotes, first) = (Contents(graph), Notes.ToArray(), 0);
            var failed = new Dictionary<Guid, string>();
            for (int index = 0, copyAt = -1; index < old.Count; index++)
            {
                if (index == copyAt) (start, startNotes, first) = (Contents(graph), Notes.ToArray(), index);
                var id = old[index].Id;
                // A step may join two nodes: the other one is gone then, with a line of the report.
                if (failed.ContainsKey(id) || Find(graph, id) is not { } node || Convert(step, graph, owner, path, node) is not { } failure) continue;
                failed[id] = failure;
                RawGraph.Replace(start["Nodes"]!.AsArray(), Find(start, id)!, SealedNode.Seal(old[index].Before!, from, step.Id, failure));
                Restore(graph, start);
                Notes.Clear();
                Notes.AddRange(startNotes);
                if (index > first) copyAt = index + 1;
                index = first - 1;
            }
            foreach (var (id, before, _) in old)
                if (failed.TryGetValue(id, out var reason))
                {
                    // What was said about the graphs inside does not count: they are as before.
                    var inside = RawGraph.AllNodes(before!).Select(RawGraph.Id).ToHashSet();
                    var above = Path(path, before!);
                    Notes.RemoveAll(note => inside.Contains(note.NodeId) && note.Step == step.Id && note.Path.StartsWith(above, StringComparison.Ordinal));
                    Notes.Add(new(ConversionNoteKind.CouldNotConvert, step.Id, id, above, reason));
                }
            return true;
        }

        // Null, or why it did not work.
        private string? Convert(IConversionStep step, JsonObject graph, JsonObject? owner, string path, JsonObject node)
        {
            var id = RawGraph.Id(node);
            var ids = RawGraph.Nodes(graph).Select(RawGraph.Id).ToArray();
            var wires = RawGraph.Wires(graph, id);
            var name = Path(path, node);
            var notes = Notes.Count;
            var reported = new HashSet<Guid>();
            try
            {
                step.Convert(new GraphLevel(graph, owner, step.Id, (about, kind, text) =>
                {
                    var aboutId = RawGraph.Id(about);
                    reported.Add(aboutId);
                    Notes.Add(new(kind, step.Id, aboutId, aboutId == id ? name : Path(path, about), text));
                }), node);
                var now = RawGraph.Nodes(graph).Select(RawGraph.Id).ToArray();
                if (now.Distinct().Count() != now.Length) return $"The step {step.Id} made two nodes with one id.";
                if (ids.Except(now).FirstOrDefault(gone => !reported.Contains(gone)) is var lost && lost != Guid.Empty)
                    return $"The step {step.Id} removed the node {lost:D} without saying so.";
                if (!reported.Contains(id) && wires.Except(RawGraph.Wires(graph, id)).Any()) return $"The step {step.Id} removed a wire of this node without saying so.";
                if (Notes.Count == notes) Notes.Add(new(ConversionNoteKind.Changed, step.Id, id, name, step.Title));
                return null;
            }
            catch (CouldNotConvertException ex) { return ex.Message; }
            // Anything else is a fault of the step or of the file. The project has to open all the same.
            catch (Exception ex) when (ex is not OutOfMemoryException) { return $"{ex.GetType().Name}: {ex.Message}"; }
        }

        /// <summary>The sealed cards at every depth: each one from its own version, and alone.</summary>
        public bool TryAgain(JsonObject graph, JsonObject? owner, string path)
        {
            var changed = false;
            foreach (var id in RawGraph.Nodes(graph).Select(RawGraph.Id).ToArray())
            {
                // Looked for each time: a card that fails puts copies of all nodes in the graph, and one that opens may take another node in.
                if (Find(graph, id) is not { } card) continue;
                if (SealedNode.Is(card)) changed |= _cards.Contains(id) && TryCard(graph, owner, path, card);
                else changed |= TryInside(card, path);
            }
            return changed;
        }

        private bool TryInside(JsonObject node, string path)
        {
            var changed = node["ChildGraph"] is JsonObject child && TryAgain(child, node, Path(path, node));
            if (RawGraph.LibraryCopy(node) is not { } library || !TryAgain(library, null, Path(path, node))) return changed;
            RawGraph.SetLibraryCopy(node, library);
            return true;
        }

        private bool TryCard(JsonObject graph, JsonObject? owner, string path, JsonObject card)
        {
            if (SealedNode.Unseal(card) is not { } content || content.Version < 1) return false;
            var steps = chain.StepsFrom(content.Version).ToArray();
            // Without the step that refused it, nothing would convert it, and the reader would get the old form.
            if (steps.All(item => item.Step.Id != content.Step)) return false;
            var id = RawGraph.Id(card);
            var start = Contents(graph);
            var earlier = Notes.ToArray();
            Notes.Clear();
            Remember([content.Node]);
            RawGraph.Replace(graph["Nodes"]!.AsArray(), card, content.Node);
            var others = RawGraph.Nodes(graph).Where(node => !ReferenceEquals(node, content.Node)).Select(RawGraph.Id).ToHashSet();
            foreach (var (step, from) in steps)
            {
                // The node, and what an earlier step made from it.
                Convert(step, from, graph, owner, path, RawGraph.Nodes(graph).Where(node => !others.Contains(RawGraph.Id(node))).ToArray());
                if (RawGraph.Nodes(graph).FirstOrDefault(node => !others.Contains(RawGraph.Id(node)) && SealedNode.Is(node)) is null) continue;
                // The card stays as it was, with the version it has.
                var reason = Notes.Last(note => note.Kind == ConversionNoteKind.CouldNotConvert);
                Restore(graph, start);
                Notes.Clear();
                Notes.AddRange(earlier);
                Notes.Add(reason with { NodeId = id, Path = Path(path, card) });
                return false;
            }
            foreach (var node in RawGraph.Nodes(graph).Where(node => !others.Contains(RawGraph.Id(node)))) TryInside(node, path);
            if (Notes.Count == 0) Notes.Add(new(ConversionNoteKind.Changed, content.Step!, id, Path(path, content.Node), "This node could be opened again."));
            Notes.InsertRange(0, earlier);
            return true;
        }

        // A step that cannot even look at a node fails again in Convert, and the node becomes a card.
        public static bool IsOldForm(IConversionStep step, JsonObject node)
        {
            try { return step.IsOldForm(node); }
            catch (Exception ex) when (ex is not OutOfMemoryException) { return true; }
        }

        private static JsonObject? Find(JsonObject graph, Guid id) => RawGraph.Nodes(graph).FirstOrDefault(node => RawGraph.Id(node) == id);

        private static string Path(string path, JsonObject node)
        {
            var name = RawGraph.Text(node, "Name") is { Length: > 0 } given ? given : RawGraph.Text(node, "Kind") ?? "?";
            return path.Length == 0 ? name : path + " / " + name;
        }

        // A copy, so that the graph object itself can stay where it is.
        private static JsonObject Contents(JsonObject graph) => new(graph.Where(IsGraph).Select(pair => KeyValuePair.Create(pair.Key, pair.Value?.DeepClone())));

        private static void Restore(JsonObject graph, JsonObject contents)
        {
            foreach (var name in graph.Where(IsGraph).Select(pair => pair.Key).Where(name => !contents.ContainsKey(name)).ToArray()) graph.Remove(name);
            foreach (var (name, value) in contents) graph[name] = value?.DeepClone();
        }

        // At the top the graph is the whole file: the packed Undo history is not a step's business and is large.
        private static bool IsGraph(KeyValuePair<string, JsonNode?> member) => member.Key != "History";
    }
}
