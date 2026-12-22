using System.IO;
using LiberaFx.Unity;
using UnityEditor.AssetImporters;

namespace LiberaFx.Unity.Editor
{
    // #290: the editor's project.lfxsettings, for LiberaFxGlobals.
    [ScriptedImporter(1, "lfxsettings")]
    public sealed class LiberaFxGlobalsListImporter : ScriptedImporter
    {
        public override void OnImportAsset(AssetImportContext context)
        {
            var list = LiberaFxGlobalsList.Create(File.ReadAllText(context.assetPath));
            list.name = Path.GetFileNameWithoutExtension(context.assetPath);
            context.AddObjectToAsset("list", list);
            context.SetMainObject(list);
        }
    }
}
