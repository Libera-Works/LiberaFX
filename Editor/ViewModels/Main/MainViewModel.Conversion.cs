using LiberaFx.Conversion;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.Project;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;

namespace LiberaFx.ViewModels.Main;

// #564: a file of an earlier version was opened. It is in today's form here, and in the old one on disk until somebody saves.
public sealed partial class MainViewModel
{
    /// <summary>Shows the report of a conversion; set by the main window.</summary>
    public Action<GraphDocumentViewModel>? ShowConversionReport { get; set; }

    private void TellConversion(GraphDocumentViewModel document, ConvertedFile conversion)
    {
        document.Converted = conversion;
        int Count(ConversionNoteKind kind) => conversion.Result.Notes.Count(note => note.Kind == kind);
        var message = LocalizationService.Shared.Get("Messages.ProjectConverted", document.FileName,
            Count(ConversionNoteKind.Changed), Count(ConversionNoteKind.PleaseCheck), Count(ConversionNoteKind.CouldNotConvert));
        SetFileStatus("Messages.ProjectConverted", document.FileName,
            Count(ConversionNoteKind.Changed), Count(ConversionNoteKind.PleaseCheck), Count(ConversionNoteKind.CouldNotConvert));
        Log.Add("Project", message);
        foreach (var note in conversion.Result.Notes.Where(note => note.Kind != ConversionNoteKind.Changed))
            Log.Add("Project", $"{LocalizationService.Shared.Get("Conversion." + note.Kind)}: {note.Path}: {note.Text}");
        // That the file is text from now on (#395) needs no window; it is the same effect.
        if (conversion.Result.Notes.Any(note => note.NodeId != Guid.Empty)) ShowConversionReport?.Invoke(document);
    }

    /// <summary>#395: what the reader said about the text of the file. The lines that it could not read are closed cards.</summary>
    private void TellProblems(GraphDocumentViewModel document, IReadOnlyList<LiberaFx.Converter.Language.EffectProblem> problems)
    {
        document.FileProblems = problems;
        const int shown = 50;
        foreach (var problem in problems.Take(shown)) Log.Add("Project", $"{document.FileName}: {problem}");
        if (problems.Count > shown) Log.Add("Project", $"{document.FileName}: +{problems.Count - shown}");
        var closed = problems.Count(problem => problem.Kind == LiberaFx.Converter.Language.EffectProblemKind.Closed);
        if (closed > 0) SetFileStatus("Messages.ProjectUnreadLines", document.FileName, closed, problems.First(problem => problem.Kind == LiberaFx.Converter.Language.EffectProblemKind.Closed).ToString());
    }

    // In another folder the paths of Effect nodes change, in every state. Old blocks with such nodes are converted for that, which can take long.
    private async Task ConvertHistoryForMoveAsync(GraphDocumentViewModel document, string? path)
    {
        if (path is null || EffectNodeAssets.SameFolder(document.Workspace.ProjectFilePath, path)) return;
        await document.Workspace.History.ConvertOldBlocksAsync(EffectNodeSchema.ParameterId,
            new Progress<(int Done, int All)>(at => SetFileStatus("Messages.ConvertingHistory", at.Done, at.All)));
    }

    /// <summary>The first time that a converted project is saved over its file.</summary>
    private static void KeepOriginal(GraphDocumentViewModel document, string? path)
    {
        if (document.Converted is not { } conversion || path is null || !File.Exists(path) ||
            document.FileKey != new Uri(Path.GetFullPath(path)).AbsoluteUri) return;
        FileConversion.KeepOriginal(path, conversion.FromVersion);
    }
}
