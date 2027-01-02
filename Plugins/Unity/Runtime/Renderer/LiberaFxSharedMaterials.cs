using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #300 (docs/design/shared-materials.md §3.1): one material object per source (a user's material, or one of LIBERA's
    /// shaders) and constant values, shared by every effect that draws with it, so a material never keeps their draws
    /// apart. Constants are set when the entry is made and never after; every other value belongs to the draw (property
    /// block) or its instances. Counted: the last Release destroys the object.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal static class LiberaFxSharedMaterials
    {
        /// <summary>A constant value: lanes (x only for a float property).</summary>
        internal readonly struct Constant
        {
            internal readonly int id;
            internal readonly Vector4 value;
            internal readonly bool vector, whole;
            internal Constant(string name, float value) : this(Shader.PropertyToID(name), value) { }
            internal Constant(int id, float value) { this.id = id; this.value = new Vector4(value, 0, 0, 0); vector = whole = false; }
            internal Constant(int id, Vector4 value) { this.id = id; this.value = value; vector = true; whole = false; }
            private Constant(int id, int value) { this.id = id; this.value = new Vector4(value, 0, 0, 0); vector = false; whole = true; }
            /// <summary>For a property of type Integer.</summary>
            internal static Constant Whole(int id, int value) => new Constant(id, value);
            internal bool Same(in Constant other) => id == other.id && vector == other.vector && whole == other.whole && value.Equals(other.value);
        }

        private sealed class Entry
        {
            internal UnityEngine.Object source;
            internal string keyword;
            internal Constant[] constants;
            internal Material material;
            internal int users, sourceState;
        }

        private static readonly List<Entry> entries = new List<Entry>();

        /// <summary>The material objects alive (tests and statistics: one per template, not per effect).</summary>
        internal static int Count => entries.Count;

        private static Material plainModel;
        /// <summary>#647: what a slot of a model shows when nobody gives it a material: white, in the colour of its particle. Unity has no default that
        /// a built game draws with. One for the run; nobody releases it.</summary>
        internal static Material PlainModel => plainModel ? plainModel
            : plainModel = new Material(Resources.Load<Shader>("LiberaGpuModelUnlit")) { name = "Libera FX Plain Model", hideFlags = HideFlags.HideAndDontSave, enableInstancing = true };

        /// <summary>A copy of source with GPU instancing on (and keyword, when given).</summary>
        internal static Material Instancing(Material source, string keyword = null) =>
            Acquire(source, source.name + " (LIBERA FX instancing)", keyword, Array.Empty<Constant>());

        /// <summary>A material of one of LIBERA's shaders with these constant values.</summary>
        internal static Material Of(Shader shader, string name, string keyword, params Constant[] constants) =>
            Acquire(shader, name, keyword, constants);

        /// <summary>The LiberaProcedural shaders' material: the blend, cull, emission and LOD Fade use of a Procedural
        /// Material, or (null) the defaults.</summary>
        internal static Material Procedural(Shader shader, LiberaFxProceduralResource pixels, string keyword = null) => pixels == null
            ? Of(shader, "Libera FX Procedural Material", keyword)
            : Blended(Of(shader, "Libera FX Procedural Material", keyword, Blend(pixels.definition,
                new Constant(keyword == LiberaFxRibbonValues.StripKeyword ? "_LiberaStripOneSided" : "_Cull",
                    pixels.definition.doubleSided ? 0 : keyword == LiberaFxRibbonValues.StripKeyword ? 1 : 2),
                new Constant("_Emission", pixels.definition.emission),
                LiberaFxLodFade.ReadsConstant(pixels.ReadsLodFade))), pixels.definition);

        /// <summary>A Procedural Material's blend as constants of LIBERA's shaders, after the given ones (#343: an opaque or
        /// masked one writes depth), and its fog.</summary>
        internal static Constant[] Blend(LiberaFxProceduralDefinition look, params Constant[] constants)
        {
            var result = new Constant[constants.Length + 5];
            constants.CopyTo(result, 0);
            var solid = look.Solid;
            result[constants.Length] = new Constant("_SrcBlend", (float)(solid ? BlendMode.One : BlendMode.SrcAlpha));
            result[constants.Length + 1] = new Constant("_DstBlend", (float)(solid ? BlendMode.Zero
                : look.blend == LiberaFxProceduralBlend.Additive ? BlendMode.One : BlendMode.OneMinusSrcAlpha));
            result[constants.Length + 2] = new Constant("_ZWrite", solid ? 1 : 0);
            result[constants.Length + 3] = new Constant("_LiberaSurface", look.Surface);
            result[constants.Length + 4] = new Constant("_LiberaFog", !look.receivesFog ? 0 : look.blend == LiberaFxProceduralBlend.Additive ? 2 : 1); // #647
            return result;
        }

        /// <summary>The material in the queue of its blend: opaque and masked ones are drawn with the opaque scene.</summary>
        internal static Material Blended(Material material, LiberaFxProceduralDefinition look)
        {
            if (look.Solid) material.renderQueue = (int)(look.blend == LiberaFxProceduralBlend.Masked ? RenderQueue.AlphaTest : RenderQueue.Geometry);
            return material;
        }

        private static Material Acquire(UnityEngine.Object source, string name, string keyword, Constant[] constants)
        {
            for (var index = entries.Count - 1; index >= 0; --index)
            {
                var entry = entries[index];
                if (!entry.material)
                {
                    entries.RemoveAt(index);
                    continue;
                }
                if (!ReferenceEquals(entry.source, source) || entry.keyword != keyword || !Same(entry.constants, constants)) continue;
                // A material edited since the copy was taken is read again, as a new copy would.
                if (source is Material edited && entry.sourceState != edited.ComputeCRC())
                {
                    entry.material.shader = edited.shader;
                    entry.material.CopyPropertiesFromMaterial(edited);
                    Fill(entry);
                }
                ++entry.users;
                return entry.material;
            }
            var made = new Entry { source = source, keyword = keyword, constants = constants, users = 1 };
            made.material = source is Material copied ? new Material(copied) : new Material((Shader)source);
            made.material.name = name;
            made.material.hideFlags = HideFlags.DontSave;
            Fill(made);
            entries.Add(made);
            return made.material;
        }

        private static void Fill(Entry entry)
        {
            if (entry.source is Material source)
            {
                entry.sourceState = source.ComputeCRC();
                entry.material.enableInstancing = true;
            }
            if (entry.keyword != null) entry.material.EnableKeyword(entry.keyword);
            foreach (var constant in entry.constants)
                if (constant.vector) entry.material.SetVector(constant.id, constant.value);
                else if (constant.whole) entry.material.SetInteger(constant.id, (int)constant.value.x);
                else entry.material.SetFloat(constant.id, constant.value.x);
        }

        private static bool Same(Constant[] left, Constant[] right)
        {
            if (left.Length != right.Length) return false;
            for (var index = 0; index < left.Length; ++index)
                if (!left[index].Same(right[index])) return false;
            return true;
        }

        /// <summary>One user less; null or a material that is not shared (the user's own) is ignored.</summary>
        internal static void Release(Material material)
        {
            if (ReferenceEquals(material, null)) return;
            for (var index = 0; index < entries.Count; ++index)
            {
                var entry = entries[index];
                if (!ReferenceEquals(entry.material, material)) continue;
                if (--entry.users > 0) return;
                entries.RemoveAt(index);
                if (!material) return;
                if (Application.isPlaying) UnityEngine.Object.Destroy(material);
                else UnityEngine.Object.DestroyImmediate(material);
                return;
            }
        }
    }
}
