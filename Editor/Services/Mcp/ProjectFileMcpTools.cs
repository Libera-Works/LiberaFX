using System.ComponentModel;
using System.Text.Json;
using Avalonia.Threading;
using LiberaFx.Models.Graph;
using LiberaFx.Converter.Cpu;
using LiberaFx.Services.Preview;
using LiberaFx.Services.Project;
using LiberaFx.Services.Gpu;
using LiberaFx.Services.Settings;
using LiberaFx.ViewModels.Graph;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

[McpServerToolType]
public sealed class ProjectFileMcpTools
{
    [McpServerTool(Name = "libera_graph_status", ReadOnly = true, OpenWorld = false)]
    [Description("Read the current document path (null for unsaved documents), graph breadcrumbs, editor problems, notes on nodes that work but have a limit to know (a decal that reads the camera follows one camera) and undo/redo availability. Unavailable to graph-scoped chat requests.")]
    public static Task<string> Status(MainViewModel documents)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        return ChatMcpExecution.InvokeAsync(() =>
        {
            var document = documents.ActiveDocument ?? throw new McpException("No document is open.");
            var graph = document.Workspace;
            var path = graph.CurrentGraphPath;
            return JsonSerializer.Serialize(new
            {
                documentId = document.Id,
                documentPath = Uri.TryCreate(document.FileKey, UriKind.Absolute, out var uri) && uri.IsFile ? uri.LocalPath : null,
                fileName = document.FileName,
                isDirty = document.IsDirty,
                isReadOnly = graph.IsReadOnly,
                breadcrumbs = graph.Breadcrumbs.Select(crumb => new
                {
                    name = crumb.Name, depth = crumb.Depth,
                    nodeId = crumb.Depth > 0 && crumb.Depth <= path.Count ? (Guid?)path[crumb.Depth - 1] : null
                }),
                problems = graph.TypeProblems.Select(problem => new { nodeId = problem.Node.Id, message = problem.Message }),
                notes = graph.Nodes.Where(node => node.HasCardNote).Select(node => new { nodeId = node.Id, message = node.CardNote }),
                canUndo = graph.History.CanUndo, canRedo = graph.History.CanRedo
            });
        });
    }

    [McpServerTool(Name = "libera_graph_open_project", Destructive = false, OpenWorld = false)]
    [Description("Open and activate an absolute local .lfxproj path without a file dialog. Preserves other open documents and their unsaved edits. Reopening an already open file activates it without discarding changes. Validates the project and restores its full history. converted in the answer: the file was from an earlier version; tell the user its lines. problems: lines of the file that could not be read or are wrong. Unavailable to graph-scoped chat requests.")]
    public static Task<string> Open(MainViewModel documents,
        [Description("Absolute local .lfxproj file path. Relative paths, network shares and URIs are rejected.")] string path) =>
        Execute(() => documents.OpenLocalProjectAsync(path));

    [McpServerTool(Name = "libera_graph_save_project", Destructive = true, OpenWorld = false)]
    [Description("Atomically save the active document and its full history to an absolute local .lfxproj path without a file dialog. Existing files require overwrite=true; another open document's destination is always rejected. Does not create directories. Unavailable to graph-scoped chat requests.")]
    public static Task<string> Save(MainViewModel documents,
        [Description("Absolute local .lfxproj destination path.")] string path,
        [Description("Explicit permission to replace an existing destination file. Defaults to false.")] bool overwrite = false) =>
        Execute(() =>
        {
            // #417: opening and saving a row of files must not remove their old undo steps by the way.
            if (documents.ActiveDocument is { FileHoldsOldHistory: true, IsDirty: false } document &&
                Path.IsPathFullyQualified(path) && document.FileKey == new Uri(Path.GetFullPath(path)).AbsoluteUri)
                throw new InvalidOperationException("Not saved: nothing was changed, and saving would remove the undo steps of an earlier " +
                    "version that this file still holds. Change the effect first, or save it to another path.");
            return documents.SaveLocalProjectAsync(path, overwrite);
        });

    [McpServerTool(Name = "libera_files_upgrade", Destructive = true, OpenWorld = false)]
    [Description("Convert files of an earlier version on disk: a project, module or library, or a folder with all below it. Only looks unless write=true. In the help: what is kept, and what the answer says.")]
    [McpToolHelp("Convert files of an earlier version of LIBERA FX on disk for good: a project (.lfxproj), a module (.lfxgroup) or a library (.lfxpoints, .lfxsprite), or all of them in a folder and below it, with every step of their Undo histories. Without write=true nothing is written, and the answer says what would be. Each original is kept beside its file as <name>.v<version>.<extension>~. A file that is open in the editor is not written: save it there. The answer counts the files and the undo steps, and details (at most 200) names each file that changed or failed; its lines are the nodes to check and those that could not be converted. Such a node stays in the project as a closed card with everything it had. An older version of LIBERA FX cannot read a converted file, so ask before you convert a shared folder. Unavailable to graph-scoped chat requests.")]
    public static async Task<string> Upgrade(MainViewModel documents,
        [Description("Absolute local path.")] string path,
        [Description("Permission to write the files.")] bool write = false)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            if (!Path.IsPathFullyQualified(path) || new Uri(Path.GetFullPath(path)).IsUnc) throw new ArgumentException("Supply an absolute local path, not a relative path or network share.");
            var open = await Dispatcher.UIThread.InvokeAsync(() => documents.Documents.Select(document => document.Workspace.ProjectFilePath).OfType<string>().ToHashSet(StringComparer.OrdinalIgnoreCase));
            var files = await Task.Run(() => FileUpgrade.RunAsync(path, write, file => open.Contains(file) ? "It is open in the editor. Save it there, or close it first." : null));
            return JsonSerializer.Serialize(new
            {
                files = files.Count,
                current = files.Count(file => file.State == UpgradeState.Current),
                written = files.Count(file => file.KeptAs is not null),
                historySteps = files.Sum(file => file.HistorySteps),
                // The files that need no word are only counted.
                details = files.Where(file => file.State != UpgradeState.Current || file.HasSealedNodes).Take(200).Select(file => new
                {
                    path = file.Path, state = file.State.ToString(), error = file.Error, keptAs = file.KeptAs, historySteps = file.HistorySteps, lostSteps = file.LostSteps,
                    changed = file.Notes.Count(note => note.Kind == LiberaFx.Conversion.ConversionNoteKind.Changed), lines = Lines(file.Notes)
                })
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or InvalidDataException or UriFormatException)
        {
            throw new McpException(ex.Message);
        }
    }

    private static IEnumerable<object> Lines(IEnumerable<LiberaFx.Conversion.ConversionNote> notes) =>
        notes.Where(note => note.Kind != LiberaFx.Conversion.ConversionNoteKind.Changed).Select(note => new { kind = note.Kind.ToString(), path = note.Path, nodeId = note.NodeId, text = note.Text });

    private static async Task<string> Execute(Func<Task<GraphDocumentViewModel>> action)
    {
        ChatMcpExecution.RequireProjectFileAccess();
        try
        {
            return await Dispatcher.UIThread.InvokeAsync(async () =>
            {
                var document = await action();
                return JsonSerializer.Serialize(new
                {
                    documentId = document.Id,
                    path = new Uri(document.FileKey!).LocalPath,
                    fileName = document.FileName,
                    isDirty = document.IsDirty,
                    nodeCount = document.Workspace.CreateSnapshot().Nodes.Count,
                    historyNodeId = document.Workspace.History.CurrentNodeId,
                    // #564: the file was in the form of an earlier version. It is converted here and stays as it is on disk until it is saved.
                    converted = document.Converted is { } converted ? new
                    {
                        fromVersion = converted.FromVersion,
                        changed = converted.Result.Notes.Count(note => note.Kind == LiberaFx.Conversion.ConversionNoteKind.Changed),
                        lines = Lines(converted.Result.Notes)
                    } : null,
                    // #395: lines of the text that could not be read (Closed: a card that stops the export and is saved as it was) or that are wrong.
                    problems = document.FileProblems.Take(50).Select(problem => new { kind = problem.Kind.ToString(), graph = problem.Graph, line = problem.Line, column = problem.Column, message = problem.Message }),
                    historyNote = document.HistoryNote // undo steps that were left out when it was opened
                });
            });
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ArgumentException or
            InvalidOperationException or NotSupportedException or InvalidDataException or JsonException)
        {
            throw new McpException(ex.Message);
        }
    }
}
