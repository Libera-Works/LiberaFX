using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Materials;

public static partial class MaterialParameterFiles
{
    private static IReadOnlyList<(string Name, string Text)> GodotFiles(MaterialParameterList list) =>
        [(BaseName(list) + ".gdshaderinc", Names(list, hlsl: false))];
}
