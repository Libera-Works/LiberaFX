using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Materials;

public static partial class MaterialParameterFiles
{
    private static IReadOnlyList<(string Name, string Text)> UnityFiles(MaterialParameterList list) =>
        [(BaseName(list) + ".hlsl", Names(list, hlsl: true))];
}
