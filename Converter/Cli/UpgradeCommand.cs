using System.Text.Encodings.Web;
using System.Text.Json;
using LiberaFx.Conversion;
using LiberaFx.Services.Project;

/// <summary>#564: <c>upgrade</c> brings files of earlier versions into today's form (docs/design/file-conversion.md).</summary>
internal static class UpgradeCommand
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true, Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping, Converters = { new System.Text.Json.Serialization.JsonStringEnumConverter() } };

    /// <summary>0: everything is in today's form. 1: something is old (with --check), has a node that could not be converted, or failed.</summary>
    public static async Task<int> RunAsync(string input, string[] options)
    {
        var check = false;
        string? report = null;
        for (var index = 0; index < options.Length; index++)
            if (options[index] == "--check" && !check) check = true;
            else if (options[index] == "--report" && index + 1 < options.Length && report is null) report = Path.GetFullPath(options[++index]);
            else
            {
                Console.Error.WriteLine($"upgrade does not know '{options[index]}'. Usage: LiberaFxConverter upgrade <file or folder> [--check] [--report <file.json>]");
                return 2;
            }
        try
        {
            var files = await FileUpgrade.RunAsync(input, write: !check, done: file => Write(file, check));
            if (report is not null) await File.WriteAllTextAsync(report, JsonSerializer.Serialize(new { check, files }, Json));
            int Count(UpgradeState state) => files.Count(file => file.State == state);
            Console.WriteLine($"{files.Count} files: {Count(UpgradeState.Converted)} {(check ? "are in an earlier form" : "converted")}, {Count(UpgradeState.Current)} are current, {Count(UpgradeState.Failed)} failed. " +
                $"Undo histories: {files.Sum(file => file.HistoryBlocks)} blocks with {files.Sum(file => file.HistorySteps)} steps {(check ? "are in an earlier form" : "converted")}, {files.Sum(file => file.LostSteps)} steps cannot be read. " +
                $"{files.Sum(file => file.Notes.Count(note => note.Kind == ConversionNoteKind.CouldNotConvert))} nodes could not be converted.");
            return files.Any(file => file.State == UpgradeState.Failed || file.HasSealedNodes || check && file.State == UpgradeState.Converted) ? 1 : 0;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or ArgumentException)
        {
            Console.Error.WriteLine(ex.Message);
            return 1;
        }
    }

    private static void Write(UpgradedFile file, bool check)
    {
        if (file.State == UpgradeState.Failed) Console.Error.WriteLine($"{file.Path}: {file.Error}");
        else if (file.State == UpgradeState.Converted)
            Console.WriteLine($"{file.Path}: {(check ? "is in an earlier form" : "converted")} ({file.Notes.Count(note => note.Kind == ConversionNoteKind.Changed)} changes, {file.HistorySteps} undo steps)");
        foreach (var note in file.Notes.Where(note => note.Kind != ConversionNoteKind.Changed))
            Console.WriteLine($"  {(note.Kind == ConversionNoteKind.CouldNotConvert ? "could not be converted" : "please check")}: {note.Path}: {note.Text}");
        if (file.LostSteps > 0) Console.WriteLine($"  {file.LostSteps} undo steps cannot be read");
    }
}
