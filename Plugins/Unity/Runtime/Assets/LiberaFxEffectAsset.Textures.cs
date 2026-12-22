using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>#357: a Procedural Texture of an effect that does not change, and the asset that shows it.</summary>
    [Serializable]
    public sealed class LiberaFxTextureBinding
    {
        /// <summary>The texture's node in the effect.</summary>
        public string nodeId = "";
        /// <summary>What the effect's texture is made of (LiberaFxProceduralDefinition.Content).</summary>
        public string content = "";
        /// <summary>The asset, or null: the effect bakes the picture itself.</summary>
        public Texture2D texture;
        /// <summary>The picture is the user's (painted over, or another texture in its place): it stays when the effect's texture is another.</summary>
        public bool userPicture;

        // Gives each texture of a scope its asset. An asset made from other content is not used: a package that was sent to a
        // running game can have changed it (LiberaFxAssetOverride).
        internal static void Apply(LiberaFxTextureBinding[] bindings, LiberaFxProceduralDescription description)
        {
            if (description == null || bindings.Length == 0) return;
            foreach (var definition in description.resources)
            {
                if (definition.kind != "ProceduralTexture" || definition.identity == null) continue;
                var binding = Array.Find(bindings, item => item.nodeId == definition.nodeId);
                if (binding != null && binding.texture && (binding.userPicture || binding.content == definition.Content))
                    definition.file = binding.texture;
            }
        }
    }

    public sealed partial class LiberaFxEffectAsset
    {
        // The .lfxp importer writes it (docs/design/material-export.md, section 9).
        [SerializeField] private LiberaFxTextureBinding[] textures = Array.Empty<LiberaFxTextureBinding>();

        /// <summary>#357: the effect's textures that do not change, each with its asset when it has one.</summary>
        public LiberaFxTextureBinding[] Textures => textures;

        public void SetTextures(LiberaFxTextureBinding[] value) => textures = value ?? Array.Empty<LiberaFxTextureBinding>();
    }
}
