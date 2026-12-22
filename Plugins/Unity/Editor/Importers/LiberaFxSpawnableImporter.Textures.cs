using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using LiberaFx.Unity;
using UnityEditor;
using UnityEditor.AssetImporters;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>#357: one row of the table that says which asset shows a texture of the effect. It is in the .meta of the .lfxp.</summary>
    [Serializable]
    public sealed class LiberaFxTextureRow
    {
        /// <summary>The effect's id and the node's id (LiberaFxTextureAssets.Id).</summary>
        public string id = "";
        /// <summary>GUID of the asset that was made for it, or "". It follows the asset wherever the user moves it.</summary>
        public string guid = "";
        /// <summary>The asset is gone and the user does not want to hear of it.</summary>
        public bool forgotten;
        /// <summary>The user's own texture in its place. It wins over everything, and no import touches it.</summary>
        public Texture2D replacement;
    }

    // #357: the import only reads the table and links; LiberaFxTextureAssets makes and updates the assets afterwards.
    public sealed partial class LiberaFxSpawnableImporter
    {
        [Tooltip("Where this effect has its textures and materials.")]
        [SerializeField] private LiberaFxAssetPlace texturesAndMaterials = LiberaFxAssetPlace.AsProject;
        [SerializeField] private LiberaFxTextureRow[] textureAssets = Array.Empty<LiberaFxTextureRow>();

        public LiberaFxTextureRow[] TextureAssets => textureAssets;

        /// <summary>This effect's own choice. Setting it imports the effect again.</summary>
        public LiberaFxAssetPlace TexturesAndMaterials
        {
            get => texturesAndMaterials;
            set { texturesAndMaterials = value; EditorUtility.SetDirty(this); SaveAndReimport(); }
        }

        internal void SetTextureAssets(IEnumerable<LiberaFxTextureRow> rows)
        {
            textureAssets = rows.ToArray();
            EditorUtility.SetDirty(this);
            SaveAndReimport();
        }

        private void BindTextures(LiberaFxEffectAsset asset, byte[] bytes, AssetImportContext context)
        {
            var effect = LiberaFxPackage.ReadInfo(bytes).AssetId;
            var bindings = LiberaFxTextureAssets.ConstantTextures(bytes);
            foreach (var binding in bindings)
            {
                var row = Array.Find(textureAssets, item => item.id == LiberaFxTextureAssets.Id(effect, binding.nodeId));
                if (row == null) continue;
                if (row.replacement)
                {
                    binding.texture = row.replacement;
                    binding.userPicture = true;
                    continue;
                }
                if (texturesAndMaterials == LiberaFxAssetPlace.InsideEffect || !GUID.TryParse(row.guid, out var guid)) continue;
                // A move, a deletion, a new picture or new import settings of the asset import the effect again.
                context.DependsOnSourceAsset(guid);
                context.DependsOnArtifact(guid);
                var path = LiberaFxTextureAssets.Existing(row.guid);
                if (path == null)
                {
                    if (!row.forgotten)
                        context.LogImportWarning($"LIBERA FX: {context.assetPath}: the asset of a texture is gone (node {binding.nodeId}). The effect plays with the picture inside it. " +
                            "In the import settings: Make Again, or Forget to hear no more of it.");
                    continue;
                }
                var made = LiberaFxTextureAssets.Made.Of(path);
                binding.userPicture = LiberaFxTextureAssets.IsEdited(path, made);
                if (binding.userPicture || made.content == binding.content) binding.texture = AssetDatabase.LoadAssetAtPath<Texture2D>(path);
            }
            asset.SetTextures(bindings);
        }
    }

    [CustomEditor(typeof(LiberaFxSpawnableImporter))]
    public sealed class LiberaFxSpawnableImporterEditor : ScriptedImporterEditor
    {
        public override void OnInspectorGUI()
        {
            base.OnInspectorGUI();
            if (targets.Length != 1 || !(target is LiberaFxSpawnableImporter importer)) return;
            var gone = importer.TextureAssets.Count(LiberaFxTextureAssets.IsGone);
            if (gone == 0) return;
            EditorGUILayout.HelpBox(gone + " texture asset(s) of this effect are gone. The effect plays with the pictures inside it.", MessageType.Info);
            using (new EditorGUILayout.HorizontalScope())
            {
                if (GUILayout.Button("Make Again")) { LiberaFxTextureAssets.MakeAgain(importer.assetPath); GUIUtility.ExitGUI(); }
                if (GUILayout.Button("Forget")) { LiberaFxTextureAssets.Forget(importer.assetPath); GUIUtility.ExitGUI(); }
            }
        }
    }
}
