using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;

namespace LiberaFx.Models.Project;

public sealed record LoadedLiberaFxProject(
    GraphSnapshot Graph,
    UndoRedoHistorySnapshot? History)
{
    /// <summary>#117: the dependency list the project was saved with (null for a project saved before it existed).</summary>
    public ProjectDependencies? Dependencies { get; init; }

    /// <summary>#564: what was converted when the file was opened, and from which version.</summary>
    public LiberaFx.Conversion.ConvertedFile? Conversion { get; init; }

    /// <summary>#395: what is wrong in the text of the file: lines that cannot be read, which are closed cards now, and what nobody uses.</summary>
    public IReadOnlyList<LiberaFx.Converter.Language.EffectProblem> Problems { get; init; } = [];

    /// <summary>#417: entries of the undo history that were damaged and left out.</summary>
    public int LostHistoryEntries { get; init; }

    /// <summary>They are whole, but in the form of an earlier version; the file holds them until it is saved.</summary>
    public bool HistoryInOldForm { get; init; }
}

public sealed record SavedLiberaFxProject(
    GraphSnapshot Graph,
    UndoRedoHistorySnapshot History)
{
    /// <summary>#417: false when the settings say that a project is saved without its undo history.</summary>
    public bool HistoryWritten { get; init; } = true;
}
