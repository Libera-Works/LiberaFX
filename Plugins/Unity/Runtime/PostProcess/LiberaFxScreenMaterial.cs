using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #526: one material of the screen in the built-in render pipeline, on the camera. The order of the components is the order on the screen,
    /// together with the game's own image effects. (In URP: the renderer feature Libera Fx Screen Material Feature.)
    /// </summary>
    [ExecuteAlways, ImageEffectAllowedInSceneView, RequireComponent(typeof(Camera)), AddComponentMenu("LIBERA FX/Libera Fx Screen Material")]
    public sealed class LiberaFxScreenMaterial : MonoBehaviour
    {
        [Tooltip("The material draws only while effects ask for this module. None: always.")]
        public LiberaFxPostProcessModule module;
        public Material material;
        Camera view;

        void OnRenderImage(RenderTexture source, RenderTexture destination)
        {
            if (!view) view = GetComponent<Camera>();
            if (material) LiberaFxPostProcessValues.HasMaterial(view);
            // Our shaders have one pass for URP and one for this pipeline (Graphics.Blit does not look at the pipeline of a SubShader); a material of
            // the game draws all its passes.
            if (!material || (module != LiberaFxPostProcessModule.None && !LiberaFxPostProcessValues.IsOn(view, module)))
            {
                Graphics.Blit(source, destination);
                return;
            }
            Graphics.Blit(source, destination, material, material.FindPass("Built-in"));
        }
    }
}
