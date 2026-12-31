using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #526: place one in the scene, and what the playing effects ask for on the screen reaches the materials of the engine's own post process.
    /// Without one, no effect changes the screen. The game weakens or turns off everything or one module here; where a module stands is set on
    /// the engine's own assets.
    /// </summary>
    [ExecuteAlways, DisallowMultipleComponent, AddComponentMenu("LIBERA FX/Libera Fx Post Process Controller")]
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public sealed class LiberaFxPostProcessController : MonoBehaviour
    {
        static readonly List<LiberaFxPostProcessController> active = new List<LiberaFxPostProcessController>();
        static bool reportedMissing;
        bool reportedSecond;

        [SerializeField, Range(0, 1), Tooltip("Weakens everything that effects ask for on the screen.")]
        float weight = 1;
        // How much of a module is taken away, at its number - 1: a module that a later version adds begins at its full weight.
        [SerializeField, HideInInspector]
        float[] moduleReductions = Array.Empty<float>();

        [SerializeField, Range(LiberaFxRadialBlur.FewestTaps, LiberaFxRadialBlur.MostTaps), Tooltip("How often Radial Blur reads the picture for each pixel. More is smoother and costs more.")]
        int radialBlurTaps = LiberaFxRadialBlur.DefaultTaps;

        /// <summary>#556: how often Radial Blur reads the picture for each pixel, 8 to 48. More is smoother and costs more.</summary>
        public int RadialBlurTaps
        {
            get => radialBlurTaps;
            set => radialBlurTaps = Mathf.Clamp(value, LiberaFxRadialBlur.FewestTaps, LiberaFxRadialBlur.MostTaps);
        }

        /// <summary>0 to 1, for every module.</summary>
        public float Weight
        {
            get => weight;
            set => weight = float.IsNaN(value) ? 0 : Mathf.Clamp01(value);
        }

        /// <summary>0 turns the module off, 1 leaves it as the effects ask for.</summary>
        public void SetModuleWeight(LiberaFxPostProcessModule module, float value)
        {
            var index = Index(module);
            if (moduleReductions.Length <= index) Array.Resize(ref moduleReductions, LiberaFxPostProcessValues.Modules);
            moduleReductions[index] = 1 - (float.IsNaN(value) ? 0 : Mathf.Clamp01(value));
        }

        public float GetModuleWeight(LiberaFxPostProcessModule module)
        {
            var index = Index(module);
            return index < moduleReductions.Length ? 1 - Mathf.Clamp01(moduleReductions[index]) : 1;
        }

        /// <summary>
        /// What the camera got in its last frame, with the weights, in the order of the documentation (a place is 0 to 1 over the view, V down).
        /// Distortion: its strength. false, and zeros, when the module changed nothing.
        /// </summary>
        public bool TryGetModuleValues(Camera camera, LiberaFxPostProcessModule module, float[] values)
        {
            if (values == null) throw new ArgumentNullException(nameof(values));
            return LiberaFxPostProcessValues.TryGet(camera, module, values);
        }

        static int Index(LiberaFxPostProcessModule module)
        {
            if (module <= LiberaFxPostProcessModule.None || (int)module > LiberaFxPostProcessValues.Modules)
                throw new ArgumentOutOfRangeException(nameof(module));
            return (int)module - 1;
        }

        /// <summary>The Controller of the camera's world: that of its preview scene, or of the open scenes.</summary>
        internal static LiberaFxPostProcessController For(Camera camera)
        {
            if (!camera) return null;
            var world = camera.scene; // valid only for the camera of a preview scene
            foreach (var item in active)
                if (item && World(item) == world) return item;
            return null;
        }

        // A preview scene is a world of its own; all open scenes are one.
        static Scene World(LiberaFxPostProcessController item) =>
            LiberaFxEditor.Current?.IsPreviewScene(item.gameObject.scene) == true ? item.gameObject.scene : default;

        /// <summary>This Controller does nothing, because another one came first.</summary>
        internal bool IsSecond => active.IndexOf(this) is var own && own > 0 && active.FindIndex(item => item && World(item) == World(this)) < own;

        static bool IsPreview(LiberaFxPostProcessController item) => item && item.gameObject.hideFlags == HideFlags.HideAndDontSave;

        internal static bool Any => active.Exists(item => !IsPreview(item));

        internal const string MissingText = "changes the screen, but the scene has no Controller for it, so nothing is seen of that. " +
            "Add a GameObject with the component Libera Fx Post Process Controller; its button adds the materials to the renderer.";

        internal static bool ReportMissing(LiberaFxEffect effect)
        {
            if (reportedMissing || active.Count != 0) return false;
            reportedMissing = true;
            Debug.LogWarning("LIBERA FX: " + (effect ? "the effect '" + effect.name + "' " : "an effect that draws into the render target Distortion ") + MissingText + " This is said once.", effect);
            return true;
        }

        void OnEnable()
        {
            // That of the live preview only fills in: one of the scene comes first, whenever it is added.
            var preview = active.FindIndex(IsPreview);
            active.Insert(preview < 0 || IsPreview(this) ? active.Count : preview, this);
            LiberaFxPostProcess.EnsureBuiltinHook();
            if (!IsSecond || reportedSecond) return;
            reportedSecond = true;
            Debug.LogWarning("LIBERA FX: '" + name + "' does nothing, because the scene already has a Libera Fx Post Process Controller. Remove one of them.", this);
        }

        void OnDisable() => active.Remove(this);
    }
}
