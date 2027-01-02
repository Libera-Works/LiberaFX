using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxEffect
    {
        // #579: this play is a rehearsal (LiberaSpawnableHostOptions.rehearsal): Core shows everything once and lets nothing out.
        private bool rehearsal;

        private const string ShadersPrepared = "#579"; // LiberaFxEffectAsset.TellOnce: nothing more to say about them

        // Only where the driver can stop the game: not in the editor, and a release build says nothing. The words are Core's.
        private void TellUnprepared(NativeSpawnableHost current)
        {
            if (!Debug.isDebugBuild || Application.isEditor || rehearsal || LiberaFxGraphics.Missing || !playedPackage.TellOnce(ShadersPrepared)) return;
            if (current.Core.UnpreparedText((uint)current.FeatureLevel, playedPackage.name, "LiberaFxPrewarm.Start(effects, camera)", out var text) == NativeResult.Ok && text.Length != 0)
                Debug.LogWarning("LIBERA FX: " + System.Text.Encoding.UTF8.GetString(text), this);
        }

        /// <summary>The compute kernels that Core names for the effect, which may be one of a prefab: nothing when it cannot play.</summary>
        internal static uint[] KernelsOf(LiberaFxEffect effect)
        {
            var found = new uint[LiberaGpuModules.All.Length];
            if (!effect || !effect.package || effect.package.PackageBytes is not { Length: > 0 } bytes) return found;
            var options = (LiberaFxCpuSpriteGpu.Enabled ? LiberaNative.LIBERA_GPU_PROGRAMS_CPU_DRAWS : 0) | (LiberaFxCpuSpriteBatches.Enabled ? LiberaNative.LIBERA_GPU_PROGRAMS_BATCHES : 0) |
                (LiberaFxTopology.Resolve(effect.topologyBackend) == LiberaFxTopologyBackend.ComputeOnly ? LiberaNative.LIBERA_GPU_PROGRAMS_CPU_TOPOLOGIES : 0) |
                LiberaNative.LIBERA_GPU_PROGRAMS_STRIP_PIXELS; // LiberaGpuTopology
            try
            {
                using var host = new NativeSpawnableHost(LiberaFxDevelopment.PlayedPackage(bytes));
                host.SetRenderer(LiberaFxGraphics.RendererId(), out _); // its Feature Level
                NativeInstance.Check(host.Core.GpuPrograms((uint)host.FeatureLevel, (uint)options, found, (uint)found.Length));
            }
            catch (System.Exception) { } // Rehearse says why
            return found;
        }

        private static bool HasSun()
        {
            foreach (var light in Light.GetLights(LightType.Directional, LiberaFxPrewarm.Layer)) if (light.shadows != LightShadows.None) return true;
            return false;
        }

        /// <summary>Plays a copy for a tenth of a second in front of a camera that nobody sees, from its start to its end in this call: no
        /// script of the game runs meanwhile but the answers to read-backs of its own, and no other camera draws. A stage and a World Field world of its own, as a preview.
        /// Returns what went wrong, or null.</summary>
        internal static string Rehearse(LiberaFxEffect effect, Camera view)
        {
            const int steps = 4; // a GPU system that waits for the events of another one, and a trail's second point
            if (!effect) return "An effect is gone.";
            var holder = new GameObject(effect.name) { hideFlags = HideFlags.HideAndDontSave, layer = LiberaFxPrewarm.Layer };
            holder.SetActive(false);
            var hidden = holder.AddComponent<LiberaFxEffect>();
            hidden.ConfigureForSession(effect.package, effect.engineBindings, true);
            hidden.rehearsal = hidden.overrideSeed = true; // no random number is taken from the game
            hidden.topologyBackend = effect.topologyBackend;
            hidden.coordinateBasis = effect.coordinateBasis;
            hidden.initialProperties = effect.initialProperties;
            hidden.EffectCameraOverride = view;
            holder.transform.position = view.transform.position + view.transform.forward * 5;
            try
            {
                LiberaFxRenderViewFilter.Rehearsal = view;
                holder.SetActive(true);
                var result = hidden.Play();
                for (var step = 0; result == NativeResult.Ok && step <= steps; ++step)
                {
                    if (step != 0) result = hidden.AdvancePreview(step / 30.0);
                    view.Render();
                    // The rows of GPU decals and lights come back frames later, when this play is over: the next step has them.
                    if (SystemInfo.supportsAsyncGPUReadback) UnityEngine.Rendering.AsyncGPUReadback.WaitAllRequests();
                }
                // A loading screen has no sun: once more with one, for the shadows that the effect casts and receives (#647).
                if (result == NativeResult.Ok && !HasSun())
                {
                    var sun = new GameObject { hideFlags = HideFlags.HideAndDontSave }.AddComponent<Light>();
                    sun.transform.SetParent(holder.transform, false);
                    sun.type = LightType.Directional;
                    sun.shadows = LightShadows.Soft;
                    sun.cullingMask = 1 << LiberaFxPrewarm.Layer;
                    sun.transform.rotation = view.transform.rotation * Quaternion.Euler(30, 30, 0);
                    view.Render();
                }
                if (result == NativeResult.Ok) effect.package.TellOnce(ShadersPrepared);
                return result == NativeResult.Ok ? null : effect.name + ": " + (hidden.LastError ?? result.ToString());
            }
            finally
            {
                LiberaFxRenderViewFilter.Rehearsal = null;
                DestroyImmediate(holder);
            }
        }
    }
}
