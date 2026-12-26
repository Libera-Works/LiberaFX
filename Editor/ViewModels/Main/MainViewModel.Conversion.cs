using LiberaFx.Conversion;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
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
        ShowConversionReport?.Invoke(document);
    }

    // In another folder the paths of Effect nodes change, in every state. Old blocks with such nodes are converted for that, which can take long.
    private async Task ConvertHistoryForMoveAsync(GraphDocumentViewModel document, string? path)
    {
        if (path is null || EffectNodeAssets.SameFolder(document.Workspace.ProjectFilePath, path)) return;
        await document.Workspace.History.ConvertOldBlocksAsync(EffectNodeSchema.ParameterId,
            new Progress<(int Done, int All)>(at => SetFileStatus("Messages.ConvertingHistory", at.Done, at.All)));
    }

    /// <summary>The file as it was, beside the new one, the first time that a converted project is saved over it. The engines and our own tools
    /// leave a name that ends with ~ alone.</summary>
    private static void KeepOriginal(GraphDocumentViewModel document, string? path)
    {
        if (document.Converted is not { } conversion || path is null || !File.Exists(path) ||
            document.FileKey != new Uri(Path.GetFullPath(path)).AbsoluteUri) return;
        var kept = Path.Combine(Path.GetDirectoryName(path)!, $"{Path.GetFileNameWithoutExtension(path)}.v{conversion.FromVersion}{Path.GetExtension(path)}~");
        if (!File.Exists(kept)) File.Copy(path, kept);
    }
}
