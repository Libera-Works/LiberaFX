using System;
using System.IO;
using LiberaFx.Unity;
using UnityEditor.AssetImporters;

namespace LiberaFx.Unity.Editor
{
    // #290, #589: the editor's project.lfxsettings, for LiberaFxGlobals and LiberaFxRenderTargetSlots. A new version of the slot block
    // (kLbTargetSlotBlock) needs a new version here, so that Unity imports the file again.
    [ScriptedImporter(2, "lfxsettings")]
    public sealed class LiberaFxGlobalsListImporter : ScriptedImporter
    {
        public override void OnImportAsset(AssetImportContext context)
        {
            var text = File.ReadAllText(context.assetPath);
            byte[] slots = null;
            // The globals are of use without the slots.
            try { slots = LiberaFxRenderTargetSlotList.Convert(text); }
            catch (InvalidOperationException error) { context.LogImportError("LIBERA FX: the render target slots of this file cannot be used. " + error.Message); }
            var list = LiberaFxGlobalsList.Create(text, slots);
            list.name = Path.GetFileNameWithoutExtension(context.assetPath);
            context.AddObjectToAsset("list", list);
            context.SetMainObject(list);
        }
    }
}
