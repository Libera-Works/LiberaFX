using System;
using System.Collections.Generic;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("LiberaFx.Unity.Universal.Editor")]
[assembly: System.Runtime.CompilerServices.InternalsVisibleTo("LiberaFx.Unity.Editor.Tests")]

namespace LiberaFx.Unity.Editor
{
    /// <summary>#526: puts the shipped materials of the screen on what the project renders with: the renderers of URP, or a camera of the built-in pipeline.</summary>
    public static class LiberaFxPostProcessSetup
    {
        /// <summary>In the order that they stand on the screen at first.</summary>
        public static readonly IReadOnlyList<LiberaFxPostProcessModule> Modules =
            ((LiberaFxPostProcessModule[])Enum.GetValues(typeof(LiberaFxPostProcessModule))).Where(module => module != LiberaFxPostProcessModule.None).ToArray();

        // Set by the assembly for URP, which exists only where URP is installed.
        internal static Func<Object[]> PipelineRenderers;
        internal static Func<Object, bool> IsComplete;
        internal static Action<Object> AddToRenderer;

        public static Material MaterialOf(LiberaFxPostProcessModule module)
        {
            // Beside the script of the Controller, wherever the package is.
            var holder = new GameObject { hideFlags = HideFlags.HideAndDontSave };
            holder.SetActive(false);
            try
            {
                var script = AssetDatabase.GetAssetPath(MonoScript.FromMonoBehaviour(holder.AddComponent<LiberaFxPostProcessController>()));
                return AssetDatabase.LoadAssetAtPath<Material>(script.Substring(0, script.LastIndexOf('/')) + "/Libera" + module + ".mat");
            }
            finally
            {
                Object.DestroyImmediate(holder);
            }
        }

        /// <summary>What still lacks a material: renderers in URP, cameras of the open scenes in the built-in pipeline.</summary>
        public static Object[] Incomplete()
        {
            if (GraphicsSettings.currentRenderPipeline) return PipelineRenderers?.Invoke()?.Where(item => !IsComplete(item)).ToArray() ?? Array.Empty<Object>();
            return Object.FindObjectsByType<Camera>(FindObjectsSortMode.None).Where(camera => Missing(camera).Any()).Cast<Object>().ToArray();
        }

        public static void Add(Object target)
        {
            if (!(target is Camera camera))
            {
                AddToRenderer?.Invoke(target);
                return;
            }
            foreach (var module in Missing(camera).ToArray())
            {
                var item = Undo.AddComponent<LiberaFxScreenMaterial>(camera.gameObject);
                item.module = module;
                item.material = MaterialOf(module);
            }
        }

        static IEnumerable<LiberaFxPostProcessModule> Missing(Camera camera) =>
            Modules.Except(camera.GetComponents<LiberaFxScreenMaterial>().Select(item => item.module));
    }
}
