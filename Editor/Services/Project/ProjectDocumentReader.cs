using System.Text.Json;
using System.Text.Json.Serialization;
using LiberaFx.Conversion;
using LiberaFx.Converter.Language;
using LiberaFx.Models;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Models.Project;
using LiberaFx.Models.Resources;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Gpu;

namespace LiberaFx.Services.Project;

/// <summary>Reads a project: JSON with the code of the effect as text (#395, docs/design/effect-ir.md). A file of an earlier form is converted in memory.</summary>
public static class ProjectDocumentReader
{
    public const int CurrentFormatVersion = FormatVersions.Project;
    private static readonly JsonSerializerOptions Options = new()
    {
        Converters = { new JsonStringEnumConverter() }
    };

    /// <param name="withHistory">False when only the graph is asked for: the undo history is not decoded then.</param>
    public static async Task<LoadedLiberaFxProject> LoadAsync(Stream stream, bool withHistory = true)
    {
        ArgumentNullException.ThrowIfNull(stream);
        var bytes = await FileConversion.ReadAllAsync(stream);
        GraphSnapshot graph;
        UndoRedoHistorySnapshot? saved;
        ProjectDependencies? dependencies;
        ConvertedFile conversion;
        IReadOnlyList<EffectProblem> problems = [];
        if (EffectFile.Is(bytes.Span))
        {
            var file = EffectFile.Read(bytes.Span);
            if (file.Module is not null) throw new InvalidDataException("This is a module of a library, not a project.");
            var read = EffectReader.Read(file);
            (graph, problems) = (read.Graph, read.Problems);
            conversion = new(bytes, CurrentFormatVersion, new(false, []));
            if (EarlierForm.Steps(graph) is { } steps) (graph, conversion) = (steps.Graph, conversion with { Result = steps.Result });
            saved = withHistory ? History(file) : null;
            try { dependencies = file.Dependencies.Deserialize<ProjectDependencies>(Options); }
            catch (JsonException error) { throw new InvalidDataException("The dependencies of the project cannot be read: " + error.Message, error); }
        }
        else
        {
            (graph, var document, conversion) = EarlierForm.Project(bytes);
            saved = withHistory ? document.History : null;
            dependencies = document.Dependencies;
        }
        graph = Normalize(graph);
        ValidateGraph(graph, problems);

        // Undo steps in the form before the compressed one are not read. A single state is the graph itself, so nothing is left out then.
        var oldSteps = saved is { Entries.Count: > 1 } && saved.Entries.Any(entry => entry.HadStateAsText);
        var history = oldSteps ? null : saved;
        // Held here, so that each block is decoded once for all that follows.
        var states = history?.Archives.Select(block => block.States).ToArray() ?? [];
        // #117: nodes whose definition is missing are in the undo steps too.
        if (states.Length > 0) UnknownNodes.Register([], [], states.SelectMany(block => block));
        var project = new LoadedLiberaFxProject(graph, null) { Conversion = conversion, Dependencies = dependencies, Problems = problems };
        if (history is null) return project with { HistoryInOldForm = oldSteps, LostHistoryEntries = oldSteps ? saved!.Entries.Count : 0 };
        int lost;
        try { history = history.Open(graph, out lost); }
        catch (InvalidDataException) { (history, lost) = (null, Math.Max(1, saved!.Entries.Count)); } // the graph opens in any case
        GC.KeepAlive(states);
        return project with { History = history, LostHistoryEntries = lost };
    }

    private static UndoRedoHistorySnapshot? History(EffectFile file)
    {
        if (file.History is null) return null;
        // What is no history is an empty one, which counts as damaged: the graph still opens.
        try { return file.History.Deserialize<UndoRedoHistorySnapshot>(Options); }
        catch (Exception error) when (error is JsonException or InvalidOperationException) { return new(Guid.Empty, Guid.Empty, Guid.Empty, 0, []); }
    }

    private static GraphSnapshot Normalize(GraphSnapshot graph)
    {
        graph = graph with
        {
            GameTags = GameTags.Normalize(graph.GameTags),
            PreviewMotion = PreviewMotion.Normalize(graph.PreviewMotion),
            TargetEngines = EngineTargets.Normalize(graph.TargetEngines),
            SortGroups = DrawOrder.Normalize(graph.SortGroups),
            LodLevels = DrawLevels.Normalize(graph.LodLevels),
            RenderView = RenderViews.Normalize(graph.RenderView)
        };
        WarmupSettings.Validate(graph.WarmupTime, graph.WarmupFps);
        FixedStepSettings.Validate(graph.FixedStepRate, graph.FixedStepMaxSteps);
        PreviewTimeRange.Validate(graph.PreviewRange);
        PreviewMotion.Validate(graph.PreviewMotion);
        return ParticleEmission.Migrate(graph);
    }

    private static void ValidateGraph(GraphSnapshot snapshot, IReadOnlyList<EffectProblem> problems)
    {
        try { GraphValidator.ValidateDocument(snapshot); }
        catch (ArgumentNullException ex)
        {
            throw new InvalidDataException("The project contains an incomplete graph snapshot.", ex);
        }
        catch (InvalidDataException ex) when (problems.FirstOrDefault(problem => problem.Kind != EffectProblemKind.Note) is { } problem && !ex.Message.Contains(problem.Message, StringComparison.Ordinal))
        {
            throw new InvalidDataException($"{ex.Message} ({problem})", ex);
        }
        if (snapshot.ResourceIdentities is { } resourceIdentities)
            ResourceIdentityStore.Validate(resourceIdentities);
    }
}
