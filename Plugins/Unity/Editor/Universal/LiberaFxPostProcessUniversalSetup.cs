using System.Collections.Generic;
using System.Linq;
using LiberaFx.Unity.Editor;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal.Editor
{
    /// <summary>
    /// #526: puts what an effect can do to the screen on a Universal Renderer: the feature that fills the buffers, then one Libera Fx Screen Material
    /// feature for each module, before URP's own post process. What is there already stays where the user has put it.
    /// </summary>
    public static class LiberaFxPostProcessUniversalSetup
    {
        const string Menu = "Assets/LIBERA FX/Add Post Process";

        [InitializeOnLoadMethod]
        static void Register()
        {
            LiberaFxPostProcessSetup.PipelineRenderers = () => (GraphicsSettings.currentRenderPipeline as UniversalRenderPipelineAsset)?.rendererDataList.ToArray()
                .Where(data => data).Cast<Object>().ToArray();
            LiberaFxPostProcessSetup.IsComplete = renderer => !(renderer is ScriptableRendererData data) || Missing(data).Count == 0;
            LiberaFxPostProcessSetup.AddToRenderer = renderer => Add((ScriptableRendererData)renderer);
        }

        [MenuItem(Menu, true)]
        static bool CanAdd() => Selection.objects.OfType<ScriptableRendererData>().Any();

        [MenuItem(Menu)]
        static void AddToSelected()
        {
            foreach (var data in Selection.objects.OfType<ScriptableRendererData>()) Add(data);
        }

        static List<LiberaFxPostProcessModule> Missing(ScriptableRendererData data)
        {
            var there = data.rendererFeatures.OfType<LiberaFxScreenMaterialFeature>().Select(feature => feature.module).ToArray();
            var missing = LiberaFxPostProcessSetup.Modules.Where(module => !there.Contains(module)).ToList();
            if (!data.rendererFeatures.OfType<LiberaFxPostProcessFeature>().Any()) missing.Insert(0, LiberaFxPostProcessModule.None);
            return missing;
        }

        public static void Add(ScriptableRendererData data)
        {
            foreach (var module in Missing(data))
            {
                if (module == LiberaFxPostProcessModule.None)
                {
                    var own = ScriptableObject.CreateInstance<LiberaFxPostProcessFeature>();
                    own.name = "LIBERA FX";
                    Insert(data, own, 0);
                    continue;
                }
                var feature = ScriptableObject.CreateInstance<LiberaFxScreenMaterialFeature>();
                feature.name = "LIBERA FX " + ObjectNames.NicifyVariableName(module.ToString());
                feature.module = module;
                feature.passMaterial = LiberaFxPostProcessSetup.MaterialOf(module);
                feature.injectionPoint = FullScreenPassRendererFeature.InjectionPoint.BeforeRenderingPostProcessing;
                Insert(data, feature, data.rendererFeatures.Count);
            }
        }

        // As URP's own inspector adds a feature: a part of the renderer's asset, in its list and in the list of ids beside it.
        static void Insert(ScriptableRendererData data, ScriptableRendererFeature feature, int at)
        {
            var saved = EditorUtility.IsPersistent(data);
            Undo.RegisterCreatedObjectUndo(feature, "Add LIBERA FX Post Process");
            if (saved) AssetDatabase.AddObjectToAsset(feature, data);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out _, out long id);
            using var renderer = new SerializedObject(data);
            var features = renderer.FindProperty("m_RendererFeatures");
            var ids = renderer.FindProperty("m_RendererFeatureMap");
            features.InsertArrayElementAtIndex(at);
            features.GetArrayElementAtIndex(at).objectReferenceValue = feature;
            while (ids.arraySize < features.arraySize - 1) ids.InsertArrayElementAtIndex(ids.arraySize);
            ids.InsertArrayElementAtIndex(at);
            ids.GetArrayElementAtIndex(at).longValue = id;
            renderer.ApplyModifiedProperties();
            data.SetDirty();
            if (!saved) return;
            EditorUtility.SetDirty(data);
            AssetDatabase.SaveAssetIfDirty(data);
        }
    }
}
