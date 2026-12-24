using System.ComponentModel;
using System.Text.Json;
using LiberaFx.Models.Graph;
using LiberaFx.ViewModels.Main;
using ModelContextProtocol;
using ModelContextProtocol.Server;

namespace LiberaFx.Services.Mcp;

// #300 (docs/design/shared-materials.md, section 4): the project's material parameters.
[McpServerToolType]
public sealed class MaterialParameterMcpTools
{
    [McpServerTool(Name = "libera_material_parameters", OpenWorld = false)]
    [Description("The active project's material parameters: named values of four floats that are passed to engine materials per particle. action: list (default), append (name, optional meaning, lanes, default; owner only when the project has none yet), retire (name). The list only grows, at most 32: entries are never renamed, moved or deleted. In the help: full names, and the shader files to write again after a change.")]
    [McpToolHelp("The active project's material parameters (#300), saved in the Project settings file (libera_project_settings_file): values a project names once, four floats each, passed to engine materials per particle as instance data, so draws that use them still merge. action: list (default), append (name, optional meaning, lanes = what x,y,z,w hold, default = four numbers; owner only when the project has none yet), retire (name). Full names are '<owner>.params/<Name>' with the project's owner (libera_project_settings_file). A parameter's place in the list is its number, so the list only grows: entries are never renamed, moved or deleted, a retired one keeps its channels and its name is not used again; at most 32, retired ones included. The result lists LIBERA FX's own (libera.params/...) too, and says how a renderer passes them. After a change the shader files must be written again: LiberaFxConverter parameters --project <settings file> --plugin unreal|unity|godot --outdir <folder>.")]
    public static async Task<string> Parameters(MainViewModel documents,
        [Description("list (default), append or retire.")] string action = "list",
        [Description("append / retire: the parameter's name (letters, digits, single '_'), for example Glow.")] string? name = null,
        [Description("append: the project's owner name, lower case, for example studio. Needed only when the project has none yet; fixed once a parameter exists; 'libera' is refused.")] string? owner = null,
        [Description("append: what the parameter is for, one line.")] string? meaning = null,
        [Description("append: what x, y, z and w hold, comma-separated, for example \"red, green, blue, strength\".")] string? lanes = null,
        [Description("append: the four default values, comma-separated, for example \"0, 0, 0, 1\" (zeros when omitted).")] string? defaults = null)
    {
        if (action is not ("list" or "append" or "retire")) throw new McpException("action must be list, append or retire.");
        return await ChatMcpExecution.InvokeAsync(() =>
        {
            var profiles = documents.TeamProfiles;
            var current = profiles.Active.Settings.EffectiveMaterialParameters;
            if (action != "list")
            {
                if (string.IsNullOrWhiteSpace(name)) throw new McpException($"{action} needs a name.");
                try
                {
                    current = action == "retire"
                        ? current.Retire(name)
                        : (string.IsNullOrEmpty(owner) ? current : current with { Owner = owner }).Append(new MaterialParameter(name, meaning ?? "", Split(lanes), Numbers(defaults)));
                }
                catch (InvalidDataException ex) { throw new McpException(ex.Message); }
                if (!profiles.SaveMaterialParameters(profiles.Active.Id, current)) throw new McpException(profiles.Status);
            }
            return JsonSerializer.Serialize(Describe(current));
        });
    }

    internal static object Describe(MaterialParameterList list) => new
    {
        owner = list.Owner.Length == 0 ? null : list.Owner,
        maximum = MaterialParameterList.Maximum,
        parameters = list.Parameters.Select((item, index) => new
        {
            name = item.Name, fullName = list.FullName(item), meaning = item.Meaning, lanes = item.Lanes ?? [],
            @default = Enumerable.Range(0, MaterialParameterList.Lanes).Select(item.DefaultLane), retired = item.Retired,
            firstChannel = MaterialParameterList.Channel(index)
        }),
        // LIBERA FX's own: "always" for the renderers that pass them without being asked; a Model Renderer's Render Output can
        // ask for those with onModel "onRequest".
        libera = LiberaMaterialParameters.Items.Select(item => new
        {
            fullName = LiberaMaterialParameters.List.FullName(item.Parameter), meaning = item.Parameter.Meaning, lanes = item.Parameter.Lanes,
            @default = item.Parameter.Default, onSprite = item.Sprite ? "always" : !item.OnRequest ? "no" : "onRequest",
            onModel = item.Model ? "always" : !item.OnRequest ? "no" : "onRequest", firstChannel = item.Channel
        }),
        passing = $"Sprite and Model Renderers, CPU and GPU: set materialParameters on the Render Output inside the renderer to the full names, comma-separated (at most {MaterialParameterPins.MaximumPerRenderer}); each becomes a Float4 input pin, param_<Name> or libera_<Name>, and an unconnected pin is the default. The numbers arrive in the material as the effect computes them, except for the two world ports (Float3 pins, Engine Materials only, #375): libera.params/WorldOffset is a way in the effect's axes and metres that arrives in the engine's world axes and units, for World Position Offset; libera.params/WorldDirection turns the axes and keeps the length. With Fixed bounds (every GPU renderer) the box and its padding must contain the World Offset. Metaball, Ribbon and Decal Renderers cannot pass any."
    };

    private static string[]? Split(string? text) =>
        string.IsNullOrWhiteSpace(text) ? null : text.Split(',', StringSplitOptions.TrimEntries);

    private static float[]? Numbers(string? text) => Split(text)?.Select(item =>
        float.TryParse(item, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var value)
            ? value : throw new McpException($"'{item}' is not a number.")).ToArray();
}
