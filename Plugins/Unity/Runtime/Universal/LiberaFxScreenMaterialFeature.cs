using UnityEngine;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    /// <summary>
    /// #526: URP's own Full Screen Pass Renderer Feature that adds no pass while its module is off. Its place in the renderer's list and its
    /// Injection Point are the order and the place on the screen. The Libera Fx Post Process Feature stands before it in the list.
    /// </summary>
    public sealed class LiberaFxScreenMaterialFeature : FullScreenPassRendererFeature
    {
        [Tooltip("The material draws only while effects ask for this module. None: always.")]
        public LiberaFxPostProcessModule module;

        public override void AddRenderPasses(ScriptableRenderer renderer, ref RenderingData renderingData)
        {
            if (passMaterial) LiberaFxPostProcessValues.HasMaterial(renderingData.cameraData.camera);
            if (module == LiberaFxPostProcessModule.None || LiberaFxPostProcessValues.IsOn(renderingData.cameraData.camera, module))
                base.AddRenderPasses(renderer, ref renderingData);
        }
    }
}
