using System;
using System.IO;
using LiberaFx.Unity;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    // #215: a soft Point Set library file (.lfxlib, exported beside an effect) becomes a LiberaFxLibraryAsset.
    [ScriptedImporter(1, new[] { "lfxlib" })]
    public sealed class LiberaFxLibraryImporter : ScriptedImporter
    {
        public override void OnImportAsset(AssetImportContext context)
        {
            try
            {
                var asset = ScriptableObject.CreateInstance<LiberaFxLibraryAsset>();
                asset.name = Path.GetFileNameWithoutExtension(context.assetPath);
                if (!asset.SetLibraryBytes(File.ReadAllBytes(context.assetPath)))
                    throw new InvalidOperationException("not a LIBERA FX library file");
                context.AddObjectToAsset("library", asset);
                context.SetMainObject(asset);
            }
            catch (Exception error)
            {
                context.LogImportError("LIBERA FX library import failed: " + error.Message);
            }
        }
    }
}
