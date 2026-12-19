using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Materials;

public static partial class MaterialParameterFiles
{
    // The engine passes custom data only to a material with a node that reads it, so a Custom node alone would read the
    // default without an error: the file says how to get the value instead of offering a read macro that can fail silently.
    private const string UnrealHead =
        "// In a Custom node: connect a Libera Parameter node to one of its inputs. GetPerInstanceCustomData(Parameters, channel,\n" +
        "// default) called directly gives the default unless the same material also uses a Libera Parameter node.\n";

    private static IReadOnlyList<(string Name, string Text)> UnrealFiles(MaterialParameterList list) =>
        [(BaseName(list) + ".ush", Names(list, hlsl: true, head: UnrealHead))];
}
