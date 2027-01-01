using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #300 (docs/design/shared-materials.md §3.3): the materials of coloured decals. A URP DecalProjector takes a colour only
    /// through its material, so decals of one colour share one copy of their source material, over every effect that draws
    /// with it. Colours are told apart at 8 bits per channel (sRGB, what a screen resolves). At most <see cref="Limit"/>
    /// colours of one source at a time: past it a decal takes the nearest colour in use. A copy no decal uses is recoloured
    /// for the next new colour; only <see cref="Spare"/> of those are kept, and all of them go with the last Decal Renderer of
    /// their source.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal sealed class LiberaFxDecalColors
    {
        internal const int Limit = 256;
        /// <summary>Copies of one source kept without a decal, for the next new colours.</summary>
        internal const int Spare = 16;

        internal sealed class Entry
        {
            internal Material material;
            internal Texture2D texture; // the default decal's 1 x 1 Base_Map
            internal Color32 key; // sRGB steps; the alpha doubles them that many times (#647: brighter than white)
            internal int users;
            internal bool idle; // in the idle list
        }

        /// <summary>Every Decal Renderer alive, for the statistics of the effect it belongs to.</summary>
        internal static readonly List<LiberaFxDecalProjectors> Renderers = new List<LiberaFxDecalProjectors>();
        private static readonly Dictionary<Material, LiberaFxDecalColors> sources = new Dictionary<Material, LiberaFxDecalColors>();
        private static readonly int DecalColorId = Shader.PropertyToID("_LiberaDecalColor");
        private static readonly int BaseMapId = Shader.PropertyToID("Base_Map");

        private readonly Material source;
        private readonly bool baseMap;
        private readonly Dictionary<int, Entry> entries = new Dictionary<int, Entry>();
        private readonly List<Entry> idle = new List<Entry>();
        private int renderers, state, followedFrame = -1;

        private LiberaFxDecalColors(Material source, bool baseMap)
        {
            this.source = source;
            this.baseMap = baseMap;
            state = source.ComputeCRC();
        }

        /// <summary>The coloured copies alive (statistics and tests).</summary>
        internal static int Count
        {
            get
            {
                var count = 0;
                foreach (var colors in sources.Values) count += colors.entries.Count;
                return count;
            }
        }

        /// <summary>The colours of source for one more Decal Renderer, or null when it cannot take one: an Engine Material
        /// without a _LiberaDecalColor property. baseMap: URP's default decal, coloured by its Base_Map.</summary>
        internal static LiberaFxDecalColors Open(Material source, bool baseMap)
        {
            if (!source || !source.HasProperty(baseMap ? BaseMapId : DecalColorId)) return null;
            if (!sources.TryGetValue(source, out var colors)) sources.Add(source, colors = new LiberaFxDecalColors(source, baseMap));
            ++colors.renderers;
            return colors;
        }

        /// <summary>One Decal Renderer less; it has released its entries.</summary>
        internal void Close()
        {
            if (--renderers > 0) return;
            sources.Remove(source);
            foreach (var entry in entries.Values)
            {
                Destroy(entry.material);
                Destroy(entry.texture);
            }
            entries.Clear();
            idle.Clear();
        }

        /// <summary>Once a frame: the copies take the values of a source the game has changed, and keep their colour.</summary>
        internal void Follow()
        {
            if (baseMap || !source || Application.isPlaying && followedFrame == Time.frameCount) return;
            followedFrame = Time.frameCount;
            var now = source.ComputeCRC();
            if (now == state) return;
            state = now;
            foreach (var entry in entries.Values)
            {
                entry.material.shader = source.shader;
                entry.material.CopyPropertiesFromMaterial(source);
                Paint(entry);
            }
        }

        /// <summary>The copy of this linear colour; exact is false when the nearest one in use stands in for it.</summary>
        internal Entry Acquire(Color linear, out bool exact)
        {
            var key = Key(linear);
            exact = true;
            if (!entries.TryGetValue(Pack(key), out var entry))
            {
                entry = Unused();
                if (entry == null && entries.Count >= Limit)
                {
                    exact = false;
                    entry = Nearest(key);
                }
                else
                {
                    if (entry != null) entries.Remove(Pack(entry.key));
                    else entry = new Entry { material = new Material(source) { name = source.name + " (Libera FX colour)", hideFlags = HideFlags.DontSave } };
                    entry.key = key;
                    Paint(entry);
                    entries.Add(Pack(key), entry);
                }
            }
            ++entry.users;
            return entry;
        }

        internal void Release(Entry entry)
        {
            if (entry == null || --entry.users > 0 || entry.idle) return;
            entry.idle = true;
            idle.Add(entry);
            while (idle.Count > Spare)
            {
                var oldest = idle[0];
                idle.RemoveAt(0);
                oldest.idle = false;
                if (oldest.users > 0) continue; // taken again since, by its own colour
                entries.Remove(Pack(oldest.key));
                Destroy(oldest.material);
                Destroy(oldest.texture);
            }
        }

        private Entry Unused()
        {
            while (idle.Count > 0)
            {
                var entry = idle[idle.Count - 1];
                idle.RemoveAt(idle.Count - 1);
                entry.idle = false;
                if (entry.users == 0) return entry; // else taken again since, by its own colour
            }
            return null;
        }

        private Entry Nearest(Color32 key)
        {
            Entry nearest = null;
            var least = int.MaxValue;
            foreach (var entry in entries.Values)
            {
                int r = entry.key.r - key.r, g = entry.key.g - key.g, b = entry.key.b - key.b;
                var brighter = (entry.key.a - key.a) * 255;
                var distance = r * r + g * g + b * b + brighter * brighter;
                if (distance >= least) continue;
                least = distance;
                nearest = entry;
            }
            return nearest;
        }

        private void Paint(Entry entry)
        {
            // #282: a LIBERA FX colour is linear already: SetVector (SetColor would convert it once more in a Linear
            // project) and a linear texture, of halves because 8 linear bits are coarse in the dark.
            var linear = new Color(Mathf.GammaToLinearSpace(entry.key.r / 255f), Mathf.GammaToLinearSpace(entry.key.g / 255f),
                Mathf.GammaToLinearSpace(entry.key.b / 255f), 1) * (1 << entry.key.a);
            linear.a = 1;
            if (!baseMap)
            {
                if (entry.material.HasProperty(DecalColorId)) entry.material.SetVector(DecalColorId, linear);
                return;
            }
            if (!entry.texture)
                entry.texture = new Texture2D(1, 1, TextureFormat.RGBAHalf, false, true) { name = "Libera FX decal colour", hideFlags = HideFlags.DontSave };
            entry.texture.SetPixel(0, 0, linear);
            entry.texture.Apply(false);
            entry.material.SetTexture(BaseMapId, entry.texture);
        }

        internal static Color32 Key(Color linear)
        {
            var doubled = Mathf.Clamp(Mathf.CeilToInt(Mathf.Log(Mathf.Max(linear.maxColorComponent, 1), 2)), 0, 16);
            var scale = 1f / (1 << doubled);
            return new Color32(Channel(linear.r * scale), Channel(linear.g * scale), Channel(linear.b * scale), (byte)doubled);
        }

        private static byte Channel(float linear) => (byte)Mathf.RoundToInt(Mathf.Clamp01(Mathf.LinearToGammaSpace(Mathf.Clamp01(linear))) * 255f);
        private static int Pack(Color32 key) => key.a << 24 | key.r << 16 | key.g << 8 | key.b;

        private static void Destroy(UnityEngine.Object value)
        {
            if (!value) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
