using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Converter.Gpu;
using LiberaFx.Models.Dependencies;
using LiberaFx.Models.Graph;
using LiberaFx.Services.Dependencies;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #201 (docs/design/shared-point-sets.md §3): the active team project's registry of shared Point Set names.
[McpServerToolType]
public sealed class SharedPointMcpTools
{
    [McpServerTool(Name = "libera_shared_point_names", OpenWorld = false)]
    [Description("The active project's shared Point Set names, under which games publish points and which External Points cards read (From = Shared name). action: list (default), set (name, attributes \"Size:Float, Tint:Float3\", members for a group; id keeps an entry), remove (confirm=true while effects read it). Export the effects that read a name again after a change. In the help: groups, limits, and which attributes are converted between axes.")]
    [McpToolHelp("The active project's registry of shared Point Set names (#201), saved in the project's Project settings file (#216, libera_project_settings_file: everyone who points at the same file reads the same list). Games publish points under a shared name (rooted at the asset that owns them: SM_Chandelier_A/Candles); an effect reads it with External Points set to From = Shared name, which stores the name's id (renames keep working) and gets the points of every publisher, relative to the effect, with the name's attributes and Alive (1 while published, 0 while a removed point fades). A group (members = ids of names with the same attributes) reads all its names. action: list (default; each name with its readers from the dependency graph), set (add or replace one entry: name, attributes as \"Size:Float, Tint:Float3\", members for a group; id keeps an existing entry, a new entry gets one; new attributes for an existing group go to all its names too, and to every group that shares one of them; the answer lists every entry that changed; a name in a group gets its attributes from the group), remove (refused while effects read it unless confirm=true; the answer names the readers). Attribute types are Float..Float4, at most 15 a name; Alive is reserved. LIBERA FX converts the attributes named Normal and Velocity (Float3), Rotation (Float4, a quaternion x, y, z, w) and Radius (Float) from the game's axes and units into the effect's, like the positions (#367); any other name arrives as sent, so numbers the game converts itself need another name. Export the effects that read the name again after a change. Names are at most 512 bytes, '/'-separated, with no empty parts.")]
    public static async Task<string> Names(MainViewModel documents,
        [Description("list (default), set or remove.")] string action = "list",
        [Description("set / remove: the entry's id (D format); set without it adds a new entry.")] string? id = null,
        [Description("set: the shared name, for example SM_Chandelier_A/Candles.")] string? name = null,
        [Description("set: attributes as \"Name:Type, ...\" (Float, Float2, Float3, Float4); empty for none.")] string? attributes = null,
        [Description("set: a group's member ids, comma-separated; omit for a plain name.")] string? members = null,
        [Description("remove: remove even though effects read it (their reads become unregistered warnings).")] bool confirm = false)
    {
        if (action is not ("list" or "set" or "remove")) throw new McpException("action must be list, set or remove.");
        await await ChatMcpExecution.InvokeAsync(() => documents.RefreshDependenciesAsync());
        var graph = ProjectDependencyService.Shared.Graph;
        return await ChatMcpExecution.InvokeAsync(() =>
        {
            var profiles = documents.TeamProfiles;
            var current = profiles.Active.EffectiveSharedPointNames;
            switch (action)
            {
                case "set":
                {
                    var entry = Entry(current, id, name, attributes, members);
                    var existing = current.FirstOrDefault(item => item.Id == entry.Id);
                    var next = existing is null ? [.. current, entry] : Models.Graph.SharedPointNames.With(current, entry);
                    // #218: other attributes for a group are for its names too, as in Settings. Attributes that are only repeated
                    // change no name, so a member that does not fit is still refused.
                    if (existing is { IsGroup: true } && entry.IsGroup && !existing.Attributes.SequenceEqual(entry.Attributes))
                        next = Models.Graph.SharedPointNames.WithAttributes(next, entry.Id, entry.Attributes);
                    Save(profiles, next);
                    var changed = next.Where(item => !current.Any(old => ReferenceEquals(old, item))).Select(item => new { id = item.Id, name = item.Name });
                    return JsonSerializer.Serialize(new { saved = Row(entry, graph), changed });
                }
                case "remove":
                {
                    var entry = current.FirstOrDefault(item => Guid.TryParse(id, out var key) && item.Id == key)
                        ?? throw new McpException($"No shared name has id '{id}'. Use action=list.");
                    var readers = Readers(entry, graph);
                    if (readers.Length > 0 && !confirm)
                        return JsonSerializer.Serialize(new { removed = false, readers, message = $"'{entry.Name}' is read by {readers.Length} node(s). Pass confirm=true to remove it anyway." });
                    IReadOnlyList<SharedPointName> rest;
                    try { rest = Models.Graph.SharedPointNames.Without(current, entry.Id); }
                    catch (InvalidDataException ex) { throw new McpException(ex.Message); }
                    Save(profiles, rest);
                    return JsonSerializer.Serialize(new { removed = true, readers });
                }
                default:
                    return JsonSerializer.Serialize(new { names = current.Select(item => Row(item, graph)), incomplete = graph.Incomplete });
            }
        });
    }

    [McpServerTool(Name = "libera_project_settings_file", OpenWorld = false)]
    [Description("The active team project's Project settings file: render target slots, shared names, material parameters, owner name, node packs, maths precision. Omit path to read; path uses another file (an empty string: the local default). owner sets the project's one owner name for good. nodePack with useNodePack switches a pack on or off. In the help: team shares, the rules for owner, node packs with a DLL.")]
    [McpToolHelp("The active team project's Project settings file (#216): the full path of the file that holds the render target slots, the shared Point Set names, the material parameters, the project's owner name and the node packs it does not use (project.lfxsettings). Point it at a team share or a file in a repository so everyone who uses that path sees the same lists; empty uses one default file in the editor's local settings folder, which nobody else sees. Omit path to read; pass path to change it (the lists are read again from the new file; a file that does not exist yet starts with the default lists and is written on the next save), or an empty string for the local default. owner sets the project's one owner name, the first part of every full name it gives out (<owner>.params/Glow): lower-case letters, digits and single '_', never 'libera', and fixed once something uses it. nodePack with useNodePack switches a pack of the project's node folder on or off (#324); a pack in the folder is used until it is switched off, the nodes of one that is off are not offered and do not convert, and effects keep the ones they have. Returns path (as set), file (the one in use), shared, owner, nodePacks (every pack in the node folder: id, version, used, the full names of its operators, or the error it is refused with; for a pack with a DLL also dll: its file name, sha256 and whether the user allows it to run. Only the user can allow it, in Settings > Node Packs; the nodes that need it do not convert before), mathPrecision, and the numbers of slots, shared names and material parameters. mathPrecision is the formula of the nodes Sin, Cos, Tan, ATan2, Pow, Exp and Log in the whole project: fast (the default, about 1e-6 off, up to 3x faster on the CPU) or exact; the parameter precision of a node (fast, exact, or empty for the project's) goes before it, and the converter puts the result into the package.")]
    public static async Task<string> SettingsFile(MainViewModel documents,
        [Description("Omit to read. A full path to set it, or \"\" for the local default.")] string? path = null,
        [Description("Omit to keep it. The project's owner name, for example studio.")] string? owner = null,
        [Description("With useNodePack: the id of a pack in the project's node folder, for example studio.nodes.fx.")] string? nodePack = null,
        [Description("With nodePack: true uses the pack, false switches it off.")] bool? useNodePack = null,
        [Description("Omit to keep it. fast or exact: the formula of Sin, Pow and the like in all effects of the project.")] string? mathPrecision = null) =>
        await ChatMcpExecution.InvokeAsync(() =>
        {
            var profiles = documents.TeamProfiles;
            if (nodePack is null != useNodePack is null) throw new McpException("Give nodePack and useNodePack together.");
            if (path is not null && !profiles.SetProjectSettingsFile(profiles.Active.Id, path)) throw new McpException(profiles.Status);
            if (owner is not null && !profiles.SaveOwner(profiles.Active.Id, owner)) throw new McpException(profiles.Status);
            if (mathPrecision is not null)
            {
                if (mathPrecision is not (MathPrecision.Fast or MathPrecision.Exact)) throw new McpException("mathPrecision is fast or exact.");
                if (!profiles.SaveMathPrecision(profiles.Active.Id, mathPrecision)) throw new McpException(profiles.Status);
            }
            if (nodePack is not null)
            {
                if (ProjectNodePacks.Found.All(item => item.Pack?.Id != nodePack))
                    throw new McpException($"No usable pack '{nodePack}' is in the project's node folder. Found: {string.Join(", ", ProjectNodePacks.Found.Select(item => item.Pack?.Id ?? item.Error))}");
                if (!profiles.SaveNodePack(profiles.Active.Id, nodePack, useNodePack!.Value)) throw new McpException(profiles.Status);
            }
            var active = profiles.Active;
            return JsonSerializer.Serialize(new
            {
                path = active.SettingsFile,
                file = profiles.ProjectSettingsPath(active),
                shared = active.SettingsFile.Length > 0,
                owner = active.Settings.Owner,
                mathPrecision = active.Settings.EffectiveMathPrecision,
                nodePacks = ProjectNodePacks.Found.Select(item => item.Pack is { } pack
                    ? (object)new
                    {
                        id = pack.Id, version = pack.Version, used = ProjectNodePacks.IsUsed(pack.Id), operators = pack.Operators.Select(own => own.Descriptor.FullName), nodes = pack.Nodes.Select(node => node.Name),
                        dll = pack.Assembly is { } dll ? new { file = dll.Name, sha256 = dll.Hash, allowed = ProjectNodePacks.IsTrusted(pack), error = ProjectNodePacks.DllError(pack.Id) } : null
                    }
                    : new { file = item.File, used = false, error = item.Error }),
                renderTargetSlots = active.EffectiveRenderTargetSlots.Count,
                sharedPointNames = active.EffectiveSharedPointNames.Count,
                materialParameters = active.Settings.EffectiveMaterialParameters.Parameters.Count
            });
        });

    private static SharedPointName Entry(IReadOnlyList<SharedPointName> current, string? id, string? name, string? attributes, string? members)
    {
        var key = Guid.Empty;
        if (id is { Length: > 0 } && !Guid.TryParse(id, out key)) throw new McpException($"'{id}' is not an id.");
        var existing = current.FirstOrDefault(item => item.Id == key);
        if (key != Guid.Empty && existing is null) throw new McpException($"No shared name has id '{id}'. Omit id to add one.");
        var columns = attributes is null && existing is not null
            ? existing.Attributes
            : Parse(attributes);
        IReadOnlyList<Guid>? group = members is null ? existing?.Members : members.Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
            .Select(item => Guid.TryParse(item, out var member) ? member : throw new McpException($"'{item}' is not an id.")).ToArray();
        return new SharedPointName(key == Guid.Empty ? Guid.NewGuid() : key, (name ?? existing?.Name ?? "").Trim(), columns, group);
    }

    private static IReadOnlyList<SharedPointAttribute> Parse(string? text)
    {
        try { return Models.Graph.SharedPointNames.ParseAttributes(text); }
        catch (InvalidDataException ex) { throw new McpException(ex.Message); }
    }

    private static void Save(Settings.TeamProfilesService profiles, IReadOnlyList<SharedPointName> names)
    {
        try { Models.Graph.SharedPointNames.Validate(names); }
        catch (InvalidDataException ex) { throw new McpException(ex.Message); }
        if (!profiles.SaveSharedPointNames(profiles.Active.Id, names)) throw new McpException(profiles.Status);
    }

    // The nodes that read the entry: External Points cards whose points channel carries its id.
    public static object[] Readers(SharedPointName entry, DependencyGraph graph) =>
        SharedPointReaders.Of(entry, graph).Select(edge => (object)new { effect = edge.From, name = graph.Find(edge.From)?.Name, nodeId = edge.NodeId, node = edge.NodeName })
            .ToArray();

    private static object Row(SharedPointName entry, DependencyGraph graph) => new
    {
        id = entry.Id, name = entry.Name, group = entry.IsGroup, members = entry.Members,
        attributes = Models.Graph.SharedPointNames.AttributeText(entry.Attributes),
        readers = Readers(entry, graph)
    };
}
