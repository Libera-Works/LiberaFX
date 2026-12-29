using System.Text;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Nodes;
using LiberaFx.Conversion;
using LiberaFx.Converter.Language;
using LiberaFx.Models;
using LiberaFx.Models.Commands;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Assets;
using LiberaFx.Services.PointSets;
using LiberaFx.Services.Sprite;

namespace LiberaFx.Services.Project;

public enum UpgradeState { Current, Converted, Failed }

/// <summary>What <see cref="FileUpgrade"/> did with a file, or would do.</summary>
/// <param name="Notes">The report of the conversion. A node that could not be converted is named each time, also when the file is current.</param>
/// <param name="HistoryBlocks">The blocks of the Undo history that were in an earlier form.</param>
/// <param name="HistorySteps">The undo steps in these blocks that are in today's form now.</param>
/// <param name="LostSteps">The undo steps in these blocks that cannot be read.</param>
/// <param name="KeptAs">The original, when the file was written.</param>
public sealed record UpgradedFile(string Path, UpgradeState State, int FromVersion, IReadOnlyList<ConversionNote> Notes,
    int HistoryBlocks = 0, int HistorySteps = 0, int LostSteps = 0, string? KeptAs = null, string? Error = null)
{
    public bool HasSealedNodes => Notes.Any(note => note.Kind == ConversionNoteKind.CouldNotConvert);
}

/// <summary>#564: converts projects, modules and libraries on disk for good, with every step of their Undo histories. It opens the result once in memory
/// before it writes it, and says in the report what of the old file it did not know.</summary>
public static class FileUpgrade
{
    private const string Project = ".lfxproj";
    private static readonly string[] Extensions = [Project, GroupAssetLibrary.FileExtension, PointSetLibrary.FileExtension, SpriteAnimationLibrary.FileExtension];

    /// <summary>A file, or all files in a folder and below it, the earlier revisions of modules too.</summary>
    /// <param name="path">The file or the folder.</param>
    /// <param name="write">False to look only.</param>
    /// <param name="refuse">Why a file must not be written, or null.</param>
    /// <param name="done">Called after each file.</param>
    public static async Task<IReadOnlyList<UpgradedFile>> RunAsync(string path, bool write, Func<string, string?>? refuse = null, Action<UpgradedFile>? done = null)
    {
        path = Path.GetFullPath(path);
        string[] files;
        if (File.Exists(path))
            files = IsKnown(path) ? [path] : throw new InvalidDataException($"{path} is no project, module or library ({string.Join(", ", Extensions)}).");
        else if (Directory.Exists(path))
            files = Directory.EnumerateFiles(path, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint, IgnoreInaccessible = false })
                .Where(IsKnown).Order(StringComparer.Ordinal).ToArray();
        else throw new FileNotFoundException($"{path} does not exist.");
        var result = new List<UpgradedFile>();
        foreach (var file in files)
        {
            UpgradedFile upgraded;
            try { upgraded = await OneAsync(file, write, refuse); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or JsonException or ArgumentException or InvalidOperationException)
            {
                upgraded = new(file, UpgradeState.Failed, 0, [], Error: ex.Message);
            }
            result.Add(upgraded);
            done?.Invoke(upgraded);
        }
        return result;
    }

    private static bool IsKnown(string path) => Extensions.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase);

    private static async Task<UpgradedFile> OneAsync(string path, bool write, Func<string, string?>? refuse)
    {
        var original = await File.ReadAllBytesAsync(path);
        var (bytes, report) = Path.GetExtension(path).ToLowerInvariant() is Project or GroupAssetLibrary.FileExtension ? AsText(path, original) : Library(path, original);
        if (bytes is null) return report;
        report = report with { State = UpgradeState.Converted };
        await RequireOpensAsync(path, bytes);
        if (!write) return report;
        if (refuse?.Invoke(path) is { } reason) throw new IOException(reason);
        var temporary = $"{path}.{Guid.NewGuid():N}.tmp~";
        try
        {
            await File.WriteAllBytesAsync(temporary, bytes);
            var written = await File.ReadAllBytesAsync(temporary);
            if (!bytes.AsSpan().SequenceEqual(written)) throw new IOException("The file on the disk is not what was written. The old file was left as it is.");
            var now = await File.ReadAllBytesAsync(path);
            if (!original.AsSpan().SequenceEqual(now)) throw new IOException("The file changed while it was converted. Run this again.");
            var kept = FileConversion.KeepOriginal(path, report.FromVersion);
            File.Move(temporary, path, overwrite: true);
            return report with { KeptAs = kept };
        }
        finally { File.Delete(temporary); }
    }

    /// <summary>#395: a project or a module, whose graphs are text now. Null when nothing in it is old.</summary>
    private static (byte[]? Bytes, UpgradedFile Report) AsText(string path, byte[] original)
    {
        var isProject = Path.GetExtension(path).Equals(Project, StringComparison.OrdinalIgnoreCase);
        EffectFile text;
        ConvertedFile conversion;
        var lost = 0;
        if (EffectFile.Is(original))
        {
            text = EffectFile.Read(original);
            var read = EffectReader.Read(text);
            conversion = new(original, FormatVersions.Project, new(false, []));
            if (EarlierForm.Steps(read.Graph) is { } steps)
            {
                conversion = conversion with { Result = steps.Result };
                if (steps.Result.Changed) text = Beside(EffectPrinter.Print(steps.Graph), text);
            }
        }
        else
        {
            var raw = JsonNode.Parse(original, null, new() { MaxDepth = 256 })!.AsObject();
            GraphSnapshot graph;
            if (isProject) (graph, _, conversion) = EarlierForm.Project(original);
            else
            {
                (var module, conversion) = EarlierForm.Module(original);
                graph = module.Graph with { AssetId = module.Id };
            }
            text = EffectPrinter.Print(graph);
            if (!isProject) text.Module = new() { ["name"] = raw["Name"]?.DeepClone(), ["revision"] = raw["Revision"]?.DeepClone(), ["locked"] = raw["Locked"]?.DeepClone() ?? false };
            text.Dependencies = raw["Dependencies"]?.DeepClone();
            // Undo steps of the form before the compressed one are not read, so they go, as with a save; the original has them.
            var steps = raw["History"]?["Entries"] as JsonArray ?? [];
            if (steps.All(entry => entry is not JsonObject step || !step.ContainsKey("State"))) text.History = raw["History"]?.DeepClone();
            else if (steps.Count > 1) lost = steps.Count;
        }
        var report = new UpgradedFile(path, UpgradeState.Current, conversion.FromVersion, conversion.Result.Notes);
        // A file in today's form may still hold old blocks: opening and saving it does not convert them.
        var old = FileConversion.Chain.HasSteps && ConvertHistory(text.History as JsonObject, ref report);
        if (lost > 0) report = report with { LostSteps = lost };
        return (conversion.Result.Changed || old ? Encoding.UTF8.GetBytes(text.Write()) : null, report);
    }

    private static EffectFile Beside(EffectFile file, EffectFile before)
    {
        (file.Module, file.Dependencies, file.History) = (before.Module, before.Dependencies, before.History);
        return file;
    }

    /// <summary>A library of points or sprites: its graph is JSON.</summary>
    private static (byte[]? Bytes, UpgradedFile Report) Library(string path, byte[] original)
    {
        var file = FileConversion.Chain.Convert(original); // also without a step: a file of a newer version is not current
        var report = new UpgradedFile(path, UpgradeState.Current, file.FromVersion, file.Result.Notes);
        if (!file.Result.Changed) return (null, report);
        var indented = original.AsSpan(0, Math.Min(original.Length, 8)).IndexOf((byte)'\n') >= 0;
        return (JsonSerializer.SerializeToUtf8Bytes(JsonNode.Parse(file.Bytes.Span, null, new() { MaxDepth = 256 }),
            new JsonSerializerOptions { MaxDepth = 256, WriteIndented = indented, Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping }), report);
    }

    // A block with a sealed card in it is looked at each time; it counts only when something in it changes.
    private static bool ConvertHistory(JsonObject? history, ref UpgradedFile report)
    {
        if (history?["Archives"] is not JsonArray blocks) return false;
        var (changed, steps, lost) = (0, 0, 0);
        for (var index = 0; index < blocks.Count; index++)
        {
            if (blocks[index]?.Deserialize<UndoHistoryArchive>() is not { Data: not null, Old: not null } block) continue;
            var (good, bad) = (0, 0);
            var renewed = block.Renew(whole => { if (whole) good++; else bad++; });
            if (ReferenceEquals(renewed, block)) { lost += bad; continue; } // nothing in it can be read: it stays as it is
            if (renewed.Version == block.Version && renewed.Data.AsSpan().SequenceEqual(block.Data)) continue;
            blocks[index] = JsonSerializer.SerializeToNode(renewed);
            (changed, steps, lost) = (changed + 1, steps + good, lost + bad);
        }
        report = report with { HistoryBlocks = changed, HistorySteps = steps, LostSteps = lost };
        return changed > 0;
    }

    private static async Task RequireOpensAsync(string path, byte[] bytes)
    {
        switch (Path.GetExtension(path).ToLowerInvariant())
        {
            case Project: await ProjectDocumentReader.LoadAsync(new MemoryStream(bytes)); break;
            case GroupAssetLibrary.FileExtension: GroupAssetLibrary.ReadAsset(new MemoryStream(bytes)); break;
            case PointSetLibrary.FileExtension: PointSetLibrary.Validate(JsonSerializer.Deserialize<PointSetLibraryAsset>(bytes, LibraryAssetStore<PointSetLibraryAsset>.Options)!); break;
        }
    }
}
