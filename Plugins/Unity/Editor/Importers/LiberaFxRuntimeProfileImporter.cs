using System.IO;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #537: Unity knows only its own text files (.txt, .json ...). A platform profile becomes a TextAsset too, for Runtime Profile of LiberaFxEffect.
    [ScriptedImporter(1, "lfxprofile")]
    public sealed class LiberaFxRuntimeProfileImporter : ScriptedImporter
    {
        public override void OnImportAsset(AssetImportContext context)
        {
            var text = new TextAsset(File.ReadAllText(context.assetPath)) { name = Path.GetFileNameWithoutExtension(context.assetPath) };
            context.AddObjectToAsset("profile", text);
            context.SetMainObject(text);
        }
    }
}
