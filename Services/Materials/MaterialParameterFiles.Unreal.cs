using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Materials;

public static partial class MaterialParameterFiles
{
    private static IReadOnlyList<(string Name, string Text)> UnrealFiles(MaterialParameterList list) =>
        [(BaseName(list) + ".ush", Names(list, hlsl: true))];
}
