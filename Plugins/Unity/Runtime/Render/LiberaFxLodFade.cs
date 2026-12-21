using UnityEngine;

namespace LiberaFx.Unity
{
    // #285 (docs/design/quality-lod.md §8.2.9): LOD Fade is a constant of (scope, camera) that the material reads. Every
    // draw is issued per camera, so the value goes into the draw's property block right before it: one set of particle
    // data for every camera, nothing evaluated again. Stored as (1 - fade, 1 - progress, direction, 0): zero, what a
    // draw without a window leaves there, is fully shown.
    internal static class LiberaFxLodFade
    {
        /// <summary>The pixel operation LOD Fade of a Procedural Material (Core LIBERA_PIXEL_LOD_FADE).</summary>
        internal const uint OperationKind = 50;
        // An engine material reads it when its shader has this property; LIBERA's shaders say it per material (the second).
        internal static readonly int Id = Shader.PropertyToID("_LiberaLodFade");
        private static readonly int ReadsId = Shader.PropertyToID("_LiberaReadsLodFade");

        /// <summary>Whether the material reads LOD Fade (its draw then takes part in LOD transition windows).</summary>
        internal static bool Reads(Material material) =>
            material && (material.HasProperty(Id) || material.HasProperty(ReadsId) && material.GetInteger(ReadsId) != 0);

        /// <summary>What Reads asks of LIBERA's shaders, in the key of a shared material (#300): programs that read LOD Fade
        /// and programs that do not have one material each, whatever the number of effects and cameras.</summary>
        internal static LiberaFxSharedMaterials.Constant ReadsConstant(bool reads) =>
            LiberaFxSharedMaterials.Constant.Whole(ReadsId, reads ? 1 : 0);

        private static bool Limited(LiberaFxDrawSort sort) => sort?.lod != null && sort.lodEntry >= 0;

        /// <summary>Before LiberaFxLodViews.Builds: a draw whose material reads the value keeps drawing through a window.</summary>
        internal static void Mark(Material material, LiberaFxDrawSort sort)
        {
            if (Limited(sort) && Reads(material)) LiberaFxLodViews.MarkFades(sort);
        }

        /// <summary>Right before a draw for camera: its value into the draw's properties (owner: the scope owner).</summary>
        internal static void Apply(MaterialPropertyBlock properties, Material material, Camera camera, LiberaFxDrawSort sort,
            Transform owner)
        {
            if (properties == null || !Limited(sort) || !Reads(material)) return;
            LiberaFxLodViews.MarkFades(sort);
            var fade = LiberaFxLodViews.FadeFor(camera, sort, owner);
            properties.SetVector(Id, new Vector4(1 - fade.x, 1 - fade.y, fade.z, 0));
        }
    }
}
