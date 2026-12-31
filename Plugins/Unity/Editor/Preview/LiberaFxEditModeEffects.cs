#if UNITY_EDITOR
using System.Collections.Generic;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// Effects that play in edit mode: the desktop preview and the Timeline preview. Unity calls neither OnDisable nor OnDestroy of a
    /// component there, so nobody would give back the buffers and the player of an effect whose object is deleted.
    /// </summary>
    [InitializeOnLoad]
    internal static class LiberaFxEditModeEffects
    {
        private static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();

        static LiberaFxEditModeEffects()
        {
            EditorApplication.update += ReleaseDestroyed;
            AssemblyReloadEvents.beforeAssemblyReload += ReleaseAll;
            EditorApplication.quitting += ReleaseAll;
        }

        internal static int Count => effects.Count;

        internal static void Add(LiberaFxEffect effect)
        {
            if (!effects.Contains(effect)) effects.Add(effect);
        }

        internal static void Remove(LiberaFxEffect effect) => effects.Remove(effect);

        /// <summary>Deleted by the user, with its scene, or by an Undo.</summary>
        internal static void ReleaseDestroyed()
        {
            for (var index = effects.Count - 1; index >= 0; --index)
                if (!effects[index]) effects[index].ReleaseInEditMode();
        }

        private static void ReleaseAll()
        {
            for (var index = effects.Count - 1; index >= 0; --index) effects[index].ReleaseInEditMode();
        }

        /// <summary>Releases what the effects below this object hold, then deletes it.</summary>
        internal static void Destroy(GameObject owner)
        {
            foreach (var effect in owner.GetComponentsInChildren<LiberaFxEffect>(true)) effect.ReleaseInEditMode();
            foreach (var runtime in owner.GetComponentsInChildren<LiberaGpuParticleRuntime>(true)) runtime.Dispose(); // one without an effect
            Object.DestroyImmediate(owner);
        }
    }
}
#endif
