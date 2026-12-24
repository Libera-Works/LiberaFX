using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Dependencies;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #290 (docs/design/global-game-io.md §2): the project's Global Game I/O list.
[McpServerToolType]
public sealed class GlobalGameIoMcpTools
{
    [McpServerTool(Name = "libera_global_game_io", OpenWorld = false)]
    [Description("The active project's Global Game I/O: inputs the game sets once for all effects, and signals all effects report to one place. action: list (default), set (without id a new entry, with id a change), remove (confirm=true when effects use it). A card uses an entry with libera_graph_set_parameter scope=\"Global\", then name. In the help: names that are not in the list, and the generated game code.")]
    [McpToolHelp("The active project's Global Game I/O (#290), saved in the Project settings file (libera_project_settings_file): inputs the game sets once for all effects, and signals all effects report to one place. action: list (default), set (without id: a new entry; with id: changes what is given, a rename keeps every effect and changes the generated code), remove (confirm=true when effects use it; game code may use an entry that no effect does). A card uses an entry: libera_graph_set_parameter scope=\"Global\" on an Input Property, Input Signal or Output Signal (in the root, a Graph Group or a Spawnable Group), then name=\"WindDirection\"; the entry's type and initial value come with it. A name that is not in the list stays provisional and the game cannot use it until it is in the list. For the game's code: LiberaFxConverter globals --project <settings file> --plugin unreal|unity|godot|c --outdir <folder>.")]
    public static async Task<string> Globals(MainViewModel documents,
        [Description("list (default), set or remove.")] string action = "list",
        [Description("set / remove: the entry's id (D format).")] string? id = null,
        [Description("set: the name: a letter, then letters, digits or _.")] string? name = null,
        [Description("set, new entry: inputProperty, inputSignal or outputSignal.")] string? kind = null,
        [Description("set: Float, Vector2, Vector3, Vector4, Color, Matrix, Bool or WorldPosition; \"\" for a signal without a value. A new type clears the initial value.")] string? type = null,
        [Description("set, inputProperty: the value until the game sets one, for example \"1, 0, 0\" or true.")] string? initial = null,
        [Description("set: what it is for, one line.")] string? note = null,
        [Description("remove: remove it even though effects use it.")] bool confirm = false)
    {
        if (action is not ("list" or "set" or "remove")) throw new McpException("action must be list, set or remove.");
        await await ChatMcpExecution.InvokeAsync(() => documents.RefreshDependenciesAsync());
        var graph = ProjectDependencyService.Shared.Graph;
        return await ChatMcpExecution.InvokeAsync(() =>
        {
            var profiles = documents.TeamProfiles;
            var key = Guid.Empty;
            if (!string.IsNullOrEmpty(id) && !Guid.TryParse(id, out key)) throw new McpException($"'{id}' is not an id.");
            var present = GlobalGameIo.Find(profiles.Active.Settings.EffectiveGlobalGameIo, key);
            if (key != Guid.Empty && present is null) throw new McpException($"No global has id '{id}'. Use action=list.");
            if (action == "remove")
            {
                if (present is null) throw new McpException("remove needs an id. Use action=list.");
                var users = Users(present.Id, graph);
                if (users.Length > 0 && !confirm)
                    return JsonSerializer.Serialize(new { removed = false, users, message = $"{users.Length} effect(s) use '{present.Name}'. Pass confirm=true to remove it anyway." });
                Save(settings => settings.Where(item => item.Id != key).ToArray());
                return JsonSerializer.Serialize(new { removed = true, users });
            }
            if (action == "set")
            {
                var newId = Guid.NewGuid();
                try
                {
                    Save(list => present is null ? [.. list, Change(new(newId, "", kind ?? throw new McpException("A new entry needs a kind.")))]
                        : list.Select(item => item.Id == key ? Change(item) : item).ToArray());
                }
                catch (InvalidDataException ex) { throw new McpException(ex.Message); }
                return JsonSerializer.Serialize(new { saved = Row(GlobalGameIo.Find(present?.Id ?? newId)!, graph) });
            }
            return JsonSerializer.Serialize(new { globals = GlobalGameIo.Current.Select(item => Row(item, graph)), incomplete = graph.Incomplete });

            GlobalGameIoEntry Change(GlobalGameIoEntry entry)
            {
                if (kind is not null && entry.Kind != kind) throw new McpException("The kind of an entry stays. Add a new entry.");
                if (name is not null || entry.Name.Length == 0) entry = entry with { Name = name?.Trim() ?? "" };
                if (type is not null && (type.Length == 0 ? null : type) != entry.Type) entry = entry with { Type = type.Length == 0 ? null : type, Initial = null };
                if (note is not null) entry = entry with { Note = note.Length == 0 ? null : note };
                return initial is null ? entry : entry with { Initial = GlobalGameIo.ParseInitial(entry.TypeIndex ?? throw new McpException($"'{entry.Type}' is not a type."), initial) };
            }

            void Save(Func<IReadOnlyList<GlobalGameIoEntry>, IReadOnlyList<GlobalGameIoEntry>> change)
            {
                if (!profiles.SaveGlobalGameIo(profiles.Active.Id, settings => settings with { GlobalGameIo = change(settings.EffectiveGlobalGameIo) }))
                    throw new McpException(profiles.Status);
            }
        });
    }

    private static object[] Users(Guid id, DependencyGraph graph) =>
        graph.DependedBy(DependencyKeys.Library(DependencyKeys.Global, id)).GroupBy(edge => edge.From)
            .Select(group => (object)new { effect = group.Key, name = graph.Find(group.Key)?.Name, nodes = group.Select(edge => edge.NodeId) }).ToArray();

    private static object Row(GlobalGameIoEntry entry, DependencyGraph graph) => new
    {
        id = entry.Id, name = entry.Name, kind = entry.Kind, type = entry.Type,
        initial = entry.IsSignal ? null : (object)entry.InitialLanes(), note = entry.Note, users = Users(entry.Id, graph)
    };
}
