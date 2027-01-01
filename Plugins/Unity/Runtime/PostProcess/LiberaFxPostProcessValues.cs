using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #526 (docs/design/post-process.md §3): for each camera, what all effects ask of each module of the screen, merged by the runtime with the
    /// Controller's weights. The values go to global names that the materials read; they are set in the camera's own commands, so that
    /// each camera has its own.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal static partial class LiberaFxPostProcessValues
    {
        internal readonly struct Value
        {
            internal readonly LiberaFxPostProcessModule Module;
            internal readonly int Id, First, Count;
            internal Value(LiberaFxPostProcessModule module, string name, int first, int count) =>
                (Module, Id, First, Count) = (module, Shader.PropertyToID(name), first, count);
        }

        sealed class View
        {
            internal readonly bool[] on = new bool[Modules + 1];
            internal readonly float[,] values = new float[Modules + 1, 8];
            internal float distortionStrength;
            internal bool shown; // a material of the screen has been there since the last Prepare
            internal readonly LiberaFxRadialBlur blur = new LiberaFxRadialBlur(); // #556
        }

        static readonly int DistortionId = Shader.PropertyToID("_LiberaDistortion");
        static readonly int DistortionStrengthId = Shader.PropertyToID("_LiberaDistortionStrength");
        static readonly Dictionary<Camera, View> views = new Dictionary<Camera, View>();
        static readonly List<Camera> dead = new List<Camera>();
        static readonly List<NativePostProcessModule> entries = new List<NativePostProcessModule>();
        static readonly NativePostProcessModule[] merged = new NativePostProcessModule[Modules];
        static readonly float[] weights = new float[Modules];
        static NativePostProcessModule[] buffer = new NativePostProcessModule[32];
        static bool reportedUnseen;

        /// <summary>Before the camera renders. distortion: what the camera's buffer Distortion will hold, or null when nothing draws into it.</summary>
        internal static unsafe void Prepare(Camera camera, RenderTexture distortion)
        {
            if (!views.TryGetValue(camera, out var view))
            {
                Prune();
                views[camera] = view = new View();
            }
            if (!view.shown && !reportedUnseen && Application.isPlaying && camera.cameraType == CameraType.Game && System.Array.IndexOf(view.on, true) >= 0)
            {
                reportedUnseen = true;
                Debug.LogWarning("LIBERA FX: effects change the screen, but the camera '" + camera.name + "' has none of the materials that show it, so nothing is " +
                    "seen of that. Press the button of the Libera Fx Post Process Controller, which adds them. This is said once.", camera);
            }
            view.shown = false;
            System.Array.Clear(view.on, 0, view.on.Length);
            System.Array.Clear(view.values, 0, view.values.Length);
            view.distortionStrength = 0;
            var controller = LiberaFxPostProcessController.For(camera);
            if (!controller)
            {
                view.blur.Release();
                return;
            }
            for (var module = 1; module <= Modules; ++module)
                weights[module - 1] = Mathf.Clamp01(controller.Weight) * controller.GetModuleWeight((LiberaFxPostProcessModule)module);
            view.distortionStrength = weights[(int)LiberaFxPostProcessModule.Distortion - 1];
            view.on[(int)LiberaFxPostProcessModule.Distortion] = distortion && view.distortionStrength > 0;
            var any = LiberaFxPostProcess.CollectModules(camera, entries);
            const int radialBlur = (int)LiberaFxPostProcessModule.RadialBlur;
            var blurs = view.blur.Prepare(camera, weights[radialBlur - 1], controller.RadialBlurTaps, out var blur);
            view.on[radialBlur] = blurs;
            for (var lane = 0; blurs && lane < 3; ++lane) view.values[radialBlur, lane] = blur[lane];
            if (!any) return;
            if (buffer.Length < entries.Count) buffer = new NativePostProcessModule[Mathf.NextPowerOfTwo(entries.Count)];
            entries.CopyTo(buffer);
            uint count;
            NativeResult result;
            fixed (NativePostProcessModule* from = buffer)
            fixed (NativePostProcessModule* to = merged)
            fixed (float* game = weights)
                result = LiberaNative.libera_post_process_merge_modules(from, (uint)entries.Count, game, Modules, to, Modules, out count);
            if (result != NativeResult.Ok) return;
            for (var index = 0; index < count; ++index)
            {
                var item = merged[index];
                if (item.module == 0 || item.module > Modules || item.module == radialBlur) continue; // of a newer library; #556: from its places
                view.on[item.module] = true;
                for (var lane = 0; lane < 8; ++lane) view.values[item.module, lane] = item.values[lane];
            }
        }

        /// <summary>The camera's world has no Controller (any more): every module is off.</summary>
        internal static void Forget(Camera camera)
        {
            if (camera && views.TryGetValue(camera, out var view)) view.blur.Release();
            views.Remove(camera);
        }

        /// <summary>A material of the screen belongs to this camera, whether its module is on or not.</summary>
        internal static void HasMaterial(Camera camera)
        {
            if (camera && views.TryGetValue(camera, out var view)) view.shown = true;
        }

        /// <summary>#556: what draws the buffer of the radial blur of this camera, or null while nothing blurs.</summary>
        internal static LiberaFxRadialBlur Blur(Camera camera) => views.TryGetValue(camera, out var view) && view.blur.IsOn ? view.blur : null;

        /// <summary>The module changes something for this camera, as of its last Prepare.</summary>
        internal static bool IsOn(Camera camera, LiberaFxPostProcessModule module) =>
            camera && views.TryGetValue(camera, out var view) && module > 0 && (int)module <= Modules && view.on[(int)module];

        internal static bool TryGet(Camera camera, LiberaFxPostProcessModule module, float[] values)
        {
            System.Array.Clear(values, 0, values.Length);
            if (!IsOn(camera, module)) return false;
            var view = views[camera];
            if (module == LiberaFxPostProcessModule.Distortion && values.Length > 0) values[0] = view.distortionStrength;
            else
                for (var lane = 0; lane < values.Length && lane < 8; ++lane) values[lane] = view.values[(int)module, lane];
            return true;
        }

        /// <summary>
        /// Sets what the materials of this camera read. distortion: the camera's buffer when it is filled already; null is black, until
        /// RecordBuffer names the buffer that has just been drawn.
        /// </summary>
        internal static void Record(CommandBuffer commands, Camera camera, RenderTexture distortion)
        {
            if (!views.TryGetValue(camera, out var view)) return;
            foreach (var item in Table)
            {
                float Lane(int lane) => lane < item.Count ? view.values[(int)item.Module, item.First + lane] : 0;
                if (item.Count == 1) commands.SetGlobalFloat(item.Id, Lane(0));
                else commands.SetGlobalVector(item.Id, new Vector4(Lane(0), Lane(1), Lane(2), Lane(3)));
            }
            commands.SetGlobalFloat(DistortionStrengthId, view.distortionStrength);
            RecordBuffer(commands, distortion);
            view.blur.Record(commands);
        }

        internal static void RecordBuffer(CommandBuffer commands, RenderTexture distortion) =>
            commands.SetGlobalTexture(DistortionId, distortion ? (Texture)distortion : Texture2D.blackTexture);

        static void Prune()
        {
            dead.Clear();
            foreach (var camera in views.Keys)
                if (!camera) dead.Add(camera);
            foreach (var camera in dead)
            {
                views[camera].blur.Release();
                views.Remove(camera);
            }
        }
    }
}
