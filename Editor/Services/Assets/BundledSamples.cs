using Avalonia.Platform;
using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Project;

namespace LiberaFx.Services.Assets;

/// <summary>The sample effects that come with the editor. The project file of a sample is its only source: to change one, open it in the
/// editor and save it, or edit its text; to add one, put its file there. Folder Samples: what the editor lists; Samples/Unlisted: what only
/// the chat tools offer.</summary>
public static class BundledSamples
{
    private const string Listed = "Samples", Unlisted = "Samples/Unlisted";

    private static readonly Dictionary<string, string> Folders =
        new[] { Listed, Unlisted }.SelectMany(folder => EditorAssets.Names(folder, ProjectFileService.FileExtension).Select(name => (name, folder)))
            .ToDictionary(item => item.name, item => item.folder, StringComparer.Ordinal);

    public static IReadOnlyList<string> Names { get; } = [.. Folders.Keys.Order(StringComparer.Ordinal)];

    /// <summary>The effect as its file has it. Its cards have the ids of the file each time: one that goes twice into a graph needs new ones.</summary>
    public static GraphSnapshot Open(string name) => Folders.TryGetValue(name, out var folder) ? Read(folder, name)
        : throw new ArgumentException("Unknown sample: " + name, nameof(name));

    /// <summary>A project file among the editor's own, as a document of its own.</summary>
    internal static GraphSnapshot Read(string folder, string name)
    {
        using var file = EditorAssets.Open(folder, name, ProjectFileService.FileExtension);
        // From memory: a read that waits would hold the thread of the user interface for ever, which waits here for its result.
        using var copy = new MemoryStream();
        file.CopyTo(copy);
        copy.Position = 0;
        return ProjectDocumentReader.LoadAsync(copy, withHistory: false).GetAwaiter().GetResult().Graph with { AssetId = null, Lines = null };
    }

    private static readonly Dictionary<string, SharedPointName[]> Shared = new()
    {
        ["CpuSharedChandelier"] = [new(new("20100000-0000-0000-0000-0000000c0001"), "SM_Chandelier/Candles", [])],
        ["DirectSharedChains"] = [new(new("19300000-0000-0000-0000-0000000c0001"), "SM_Chandelier/Chain", [new SharedPointAttribute(PointSetConstraintCompilation.InvMassColumn)])] // #193
    };

    /// <summary>The shared names of Point Sets that a sample reads (#201): whoever adds the sample to a project registers them, so it compiles at once.</summary>
    public static IReadOnlyList<SharedPointName> SharedNames(string name) => Shared.GetValueOrDefault(name, []);

    /// <summary>Every shared name that the samples read, for what compiles all of them.</summary>
    public static IReadOnlyList<SharedPointName> AllSharedNames => [.. Shared.Values.SelectMany(names => names)];
}
