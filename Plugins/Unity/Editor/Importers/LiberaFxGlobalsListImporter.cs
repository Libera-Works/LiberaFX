using System;
using System.IO;
using LiberaFx.Unity;
using UnityEditor.AssetImporters;

namespace LiberaFx.Unity.Editor
{
    // #290, #589: the editor's project.lfxsettings, for LiberaFxGlobals and LiberaFxRenderTargetSlots. A new version of one of the
    // two blocks (kLbTargetSlotBlock, LFGI) needs a new version here, so that Unity imports the file again.
    [ScriptedImporter(3, "lfxsettings")]
    public sealed class LiberaFxGlobalsListImporter : ScriptedImporter
    {
        public override void OnImportAsset(AssetImportContext context)
        {
            var text = File.ReadAllText(context.assetPath);
            byte[] slots = null, globals = null;
            // Each is of use without the other.
            try { globals = LiberaFxGlobalList.Convert(text); }
            catch (InvalidOperationException error) { context.LogImportError("LIBERA FX: the globals of this file cannot be used. " + error.Message); }
            try { slots = LiberaFxRenderTargetSlotList.Convert(text); }
            catch (InvalidOperationException error) { context.LogImportError("LIBERA FX: the render target slots of this file cannot be used. " + error.Message); }
            var list = LiberaFxGlobalsList.Create(globals, slots);
            list.name = Path.GetFileNameWithoutExtension(context.assetPath);
            context.AddObjectToAsset("list", list);
            context.SetMainObject(list);
        }
    }

    /// <summary>#589: the project's globals as the block that a game reads. The importer of project.lfxsettings uses it; a build script of
    /// your own can too.</summary>
    public static class LiberaFxGlobalList
    {
        /// <summary>json: the editor's project.lfxsettings. For LiberaFxGlobals.SetList of the same version of LIBERA FX. Throws with the
        /// entry that is wrong.</summary>
        public static byte[] Convert(string json) => LiberaFxGlobals.Convert(json ?? throw new ArgumentNullException(nameof(json)));
    }
}
