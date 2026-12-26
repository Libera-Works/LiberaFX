using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #150 (docs/design/light-renderer.md section 5) the engine lights of one Light Renderer card in one scope instance: one point light per
    // slot of Core's choice, without shadows and without a part in baked light. A light keeps its object while it is on.
    internal sealed unsafe class LiberaFxEngineLights
    {
        // Built-in's point light arrives as 1 / (1 + 25 (d / range)^2), and from 0.8 of the range on it falls to nothing, whatever the
        // distance is in metres (measured). With this strength and this part of the radius as its range it equals Core's falloff at half
        // the radius; at a third it has 0.8 of it, at 0.7 it has 1.6.
        internal const float BuiltinStrength = 32, BuiltinRange = .88f;

        /// <summary>Set by the pipeline's own assembly: what in the project's settings keeps its lights dark, or null.</summary>
        internal static System.Func<string> Problem;

        static bool warned;
        readonly Transform parent;
        readonly string name;
        readonly List<Light> pool = new List<Light>();
        readonly List<bool> on = new List<bool>();

        internal LiberaFxEngineLights(Transform parent, string nodeId)
        {
            this.parent = parent;
            name = "Libera FX light " + nodeId;
        }

        internal int Count { get; private set; }

        // items: ascending by slot, in Unity's world. unitsPerMetre: 1 lights a white matte surface at one metre to white.
        internal void Show(NativeLight* items, int count, float unitsPerMetre)
        {
            for (var slot = 0; slot < on.Count; ++slot) on[slot] = false;
            var builtin = !GraphicsSettings.currentRenderPipeline;
            var linear = QualitySettings.activeColorSpace == ColorSpace.Linear && GraphicsSettings.lightsUseLinearIntensity;
            Count = 0;
            for (var index = 0; index < count; ++index)
            {
                ref var item = ref items[index];
                var top = Mathf.Max(item.color[0], Mathf.Max(item.color[1], item.color[2]));
                if (!(top > 0) || !(item.radius > 0)) continue;
                var light = At((int)item.slot);
                light.transform.position = new Vector3((float)item.position[0], (float)item.position[1], (float)item.position[2]);
                light.range = builtin ? item.radius * BuiltinRange : item.radius;
                light.color = new Color(item.color[0] / top, item.color[1] / top, item.color[2] / top).gamma;
                var strength = top * unitsPerMetre * unitsPerMetre;
                if (builtin) strength *= BuiltinStrength / (item.radius * item.radius);
                light.intensity = linear ? strength : Mathf.LinearToGammaSpace(strength);
                on[(int)item.slot] = true;
                ++Count;
            }
            for (var slot = 0; slot < pool.Count; ++slot)
                if (pool[slot] && pool[slot].enabled != on[slot]) pool[slot].enabled = on[slot];
            if (Count == 0 || warned || !(Problem?.Invoke() is string problem)) return;
            warned = true;
            Debug.LogWarning("LIBERA FX: " + problem);
        }

        // Tests: the light of a slot, or null.
        internal Light Slot(int slot) => slot < pool.Count && pool[slot] && pool[slot].enabled ? pool[slot] : null;

        Light At(int slot)
        {
            while (pool.Count <= slot)
            {
                pool.Add(null);
                on.Add(false);
            }
            if (pool[slot]) return pool[slot];
            var made = new GameObject(name)
                { hideFlags = LiberaFxDecalProjectors.ProjectorHideFlags(Application.isPlaying), layer = parent.gameObject.layer };
            made.transform.SetParent(parent, false);
            var light = pool[slot] = made.AddComponent<Light>();
            light.enabled = false;
            light.type = LightType.Point;
            light.shadows = LightShadows.None;
            light.bounceIntensity = 0;
            return light;
        }

        internal void Dispose()
        {
            foreach (var light in pool)
            {
                if (!light) continue;
                if (Application.isPlaying) Object.Destroy(light.gameObject);
                else Object.DestroyImmediate(light.gameObject);
            }
            pool.Clear();
            on.Clear();
            Count = 0;
        }
    }
}
