using System;
using System.Collections;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Shared pieces of the Unity pixel checks (#175, docs/design/visual-checks.md): a URP asset with a Decal renderer
    /// feature saved in the project as a user sets it up, a gray lit ground with a sun, a camera capture to PNG and the
    /// footprint of the pixels that differ from the ground.
    /// </summary>
    internal static class LiberaVisualScene
    {
        const string UrpFolder = "Assets/LiberaFxVisualCheckUrp";
        const string UrpPath = UrpFolder + "/VisualCheckUrp.asset";
        const string RendererPath = UrpFolder + "/VisualCheckUrp_Renderer.asset";

        // URP as a user sets it up, saved in the project: a URP asset with the Universal Renderer, a Decal renderer
        // feature stored as a sub-asset of the renderer (as the renderer's "Add Renderer Feature" does) and the camera
        // depth texture (soft particles read it). Reached through reflection: the Editor assembly does not reference URP.
        internal static RenderPipelineAsset CreateUrp(out string note)
        {
            note = "";
            var assetType = Type.GetType("UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset, Unity.RenderPipelines.Universal.Runtime");
            var dataBase = Type.GetType("UnityEngine.Rendering.Universal.ScriptableRendererData, Unity.RenderPipelines.Universal.Runtime");
            var decalType = Type.GetType("UnityEngine.Rendering.Universal.DecalRendererFeature, Unity.RenderPipelines.Universal.Runtime");
            var rendererType = Type.GetType("UnityEngine.Rendering.Universal.RendererType, Unity.RenderPipelines.Universal.Runtime");
            if (assetType == null || dataBase == null || decalType == null || rendererType == null) { note = "com.unity.render-pipelines.universal is not installed"; return null; }
            AssetDatabase.DeleteAsset(UrpFolder);
            AssetDatabase.CreateFolder("Assets", "LiberaFxVisualCheckUrp");
            var createRenderer = assetType.GetMethod("CreateRendererAsset", BindingFlags.NonPublic | BindingFlags.Static);
            if (createRenderer == null) { note = "UniversalRenderPipelineAsset.CreateRendererAsset not found"; return null; }
            var data = (ScriptableObject)createRenderer.Invoke(null, new object[] { RendererPath, Enum.ToObject(rendererType, 1), false, "Renderer" });
            var feature = ScriptableObject.CreateInstance(decalType);
            feature.name = "Decal";
            AssetDatabase.AddObjectToAsset(feature, data);
            AssetDatabase.TryGetGUIDAndLocalFileIdentifier(feature, out var _, out long localId);
            var serialized = new SerializedObject(data);
            var features = serialized.FindProperty("m_RendererFeatures");
            features.arraySize++;
            features.GetArrayElementAtIndex(features.arraySize - 1).objectReferenceValue = feature;
            var map = serialized.FindProperty("m_RendererFeatureMap");
            map.arraySize++;
            map.GetArrayElementAtIndex(map.arraySize - 1).longValue = localId;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            EditorUtility.SetDirty(data);
            var create = assetType.GetMethod("Create", BindingFlags.Public | BindingFlags.Static, null, new[] { dataBase }, null);
            var asset = (RenderPipelineAsset)create.Invoke(null, new object[] { data });
            AssetDatabase.CreateAsset(asset, UrpPath);
            var settings = new SerializedObject(asset);
            foreach (var (name, value) in new (string, int)[] { ("m_RequireDepthTexture", 1), ("m_MSAA", 1), ("m_SupportsHDR", 0) })
            {
                var property = settings.FindProperty(name);
                if (property == null) { note += "no " + name + "; "; continue; }
                if (property.propertyType == SerializedPropertyType.Boolean) property.boolValue = value != 0;
                else property.intValue = value;
            }
            var renderScale = settings.FindProperty("m_RenderScale");
            if (renderScale != null) renderScale.floatValue = 1f;
            settings.ApplyModifiedPropertiesWithoutUndo();
            AssetDatabase.SaveAssets();
            AssetDatabase.Refresh();
            var technique = decalType.GetMethod("GetTechnique", BindingFlags.NonPublic | BindingFlags.Instance, null, new[] { dataBase }, null);
            note += "saved " + UrpPath + "; technique " + technique?.Invoke(feature, new object[] { data }) + "; ";
            return asset;
        }

        // URP through reflection (the Editor assembly does not reference URP): a renderer with LiberaFxPostProcessFeature,
        // for this session only.
        internal static RenderPipelineAsset CreateUrpWithPostProcess(out string note)
        {
            note = "";
            var assetType = Type.GetType("UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset, Unity.RenderPipelines.Universal.Runtime");
            var dataBase = Type.GetType("UnityEngine.Rendering.Universal.ScriptableRendererData, Unity.RenderPipelines.Universal.Runtime");
            var featureType = Type.GetType("LiberaFx.Unity.Universal.LiberaFxPostProcessFeature, LiberaFx.Unity.Universal");
            if (assetType == null || dataBase == null) { note = "com.unity.render-pipelines.universal is not installed"; return null; }
            if (featureType == null) { note = "LiberaFx.Unity.Universal is not compiled"; return null; }
            var create = assetType.GetMethod("Create", BindingFlags.Public | BindingFlags.Static, null, new[] { dataBase }, null);
            if (create == null) { note = "UniversalRenderPipelineAsset.Create(ScriptableRendererData) not found"; return null; }
            // The default renderer (as LiberaDrawOrderVerification), then the feature added to it.
            var asset = (RenderPipelineAsset)create.Invoke(null, new object[] { null });
            var list = assetType.GetField("m_RendererDataList", BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(asset) as Array;
            var data = list != null && list.Length > 0 ? list.GetValue(0) as ScriptableObject : null;
            if (data == null) { note = "the URP asset has no renderer data"; return null; }
            var feature = ScriptableObject.CreateInstance(featureType);
            feature.name = "LIBERA FX";
            ((IList)dataBase.GetProperty("rendererFeatures").GetValue(data)).Add(feature);
            (dataBase.GetField("m_RendererFeatureMap", BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(data) as IList)?.Add(0L);
            dataBase.GetMethod("SetDirty", BindingFlags.Public | BindingFlags.Instance, null, Type.EmptyTypes, null)?.Invoke(data, null);
            foreach (var (name, value) in new (string, object)[] { ("msaaSampleCount", 1), ("supportsHDR", false), ("renderScale", 1f) })
            {
                try { assetType.GetProperty(name)?.SetValue(asset, value); }
                catch (Exception error) { note += name + ": " + error.GetBaseException().Message + "; "; }
            }
            return asset;
        }

        internal static RenderPipelineAsset SavedUrp() => AssetDatabase.LoadAssetAtPath<RenderPipelineAsset>(UrpPath);

        // URP's Deferred rendering path, until the next CreateUrp.
        internal static void UseDeferred() => SetRenderer("renderingMode", "Deferred");

        // An enum property of the saved Universal Renderer, until the next CreateUrp.
        internal static void SetRenderer(string property, string value)
        {
            var data = AssetDatabase.LoadAssetAtPath<ScriptableObject>(RendererPath);
            var setting = data.GetType().GetProperty(property);
            setting.SetValue(data, Enum.Parse(setting.PropertyType, value));
        }

        // A check that the menu or the batch starts, in URP; then the pipeline from before.
        internal static int InUrp(Func<int> verify)
        {
            var (project, quality) = (GraphicsSettings.defaultRenderPipeline, QualitySettings.renderPipeline);
            var cameras = 0;
            void Count(ScriptableRenderContext context, Camera camera) => cameras++;
            RenderPipelineManager.beginCameraRendering += Count;
            try
            {
                var urp = CreateUrp(out var note);
                if (urp == null) { Debug.LogError("URP: " + note); return 1; }
                UsePipeline(urp);
                var result = verify();
                Debug.Log($"URP drew {cameras} cameras.");
                if (result == 0 && cameras == 0) { Debug.LogError("The checks passed, but URP drew no camera."); return 1; }
                return result;
            }
            finally
            {
                RenderPipelineManager.beginCameraRendering -= Count;
                GraphicsSettings.defaultRenderPipeline = project;
                QualitySettings.renderPipeline = quality;
            }
        }

        internal static void UsePipeline(RenderPipelineAsset pipeline)
        {
            GraphicsSettings.defaultRenderPipeline = pipeline;
            QualitySettings.renderPipeline = pipeline;
        }

        // A 30 x 30 m black URP Lit receiver ground at y = 0 and a sun of intensity 1 straight down: no ambient light, no
        // reflections. #282: the same empty black world as Unreal's and Godot's checks.
        internal static void GroundAndSun()
        {
            var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
            ground.transform.localScale = new Vector3(3, 1, 3);
            // #282 an empty black world: the ground is only a receiver (decals land on it, soft sprites fade at its depth)
            // and shows nothing itself: albedo 0, no specular highlights or environment reflections.
            var lit = new Material(Shader.Find(GraphicsSettings.currentRenderPipeline ? "Universal Render Pipeline/Lit" : "Standard"));
            lit.SetColor(GraphicsSettings.currentRenderPipeline ? "_BaseColor" : "_Color", Color.black);
            lit.SetFloat(GraphicsSettings.currentRenderPipeline ? "_Smoothness" : "_Glossiness", 0);
            lit.SetFloat("_SpecularHighlights", 0);
            lit.EnableKeyword("_SPECULARHIGHLIGHTS_OFF");
            lit.SetFloat("_EnvironmentReflections", 0);
            lit.EnableKeyword("_ENVIRONMENTREFLECTIONS_OFF");
            ground.GetComponent<MeshRenderer>().sharedMaterial = lit;
            RenderSettings.ambientMode = AmbientMode.Flat;
            RenderSettings.ambientLight = Color.black;
            RenderSettings.skybox = null;
            RenderSettings.reflectionIntensity = 0;
            var light = new GameObject("Sun").AddComponent<Light>();
            light.type = LightType.Directional;
            light.intensity = 1;
            light.transform.rotation = Quaternion.Euler(90, 0, 0);
        }

        internal static Texture2D Capture(Camera camera, int width, int height, string label)
        {
            var target = new RenderTexture(width, height, 24);
            var previous = RenderTexture.active;
            camera.targetTexture = target;
            try
            {
                camera.Render();
                RenderTexture.active = target;
                var image = new Texture2D(width, height, TextureFormat.RGBA32, false);
                image.ReadPixels(new Rect(0, 0, width, height), 0, 0);
                image.Apply();
                LiberaTestCapture.Save(image, label);
                File.WriteAllBytes(Path.Combine(Directory.GetParent(Application.dataPath).FullName, label + ".png"), image.EncodeToPNG());
                return image;
            }
            finally
            {
                camera.targetTexture = null;
                RenderTexture.active = previous;
                Object.DestroyImmediate(target);
            }
        }

        // #223 an HDR capture: the camera renders into a half-float target, so colours brighter than white survive.
        // Returns the linear pixels, row by row from the bottom.
        internal static Color[] CaptureHdr(Camera camera, int width, int height, string label)
        {
            var target = new RenderTexture(width, height, 24, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear);
            var previous = RenderTexture.active;
            var allowHdr = camera.allowHDR;
            camera.allowHDR = true;
            camera.targetTexture = target;
            try
            {
                camera.Render();
                RenderTexture.active = target;
                var image = new Texture2D(width, height, TextureFormat.RGBAHalf, false, true);
                image.ReadPixels(new Rect(0, 0, width, height), 0, 0);
                image.Apply();
                var pixels = image.GetPixels();
                // #282 the HDR preview of every engine: linear / 4, written as sRGB (so 4 shows as white).
                var quarter = new Color[pixels.Length];
                for (var i = 0; i < pixels.Length; i++) quarter[i] = new Color(pixels[i].r / 4, pixels[i].g / 4, pixels[i].b / 4, 1);
                var saved = new Texture2D(width, height, TextureFormat.RGBAHalf, false, true);
                saved.SetPixels(quarter);
                saved.Apply();
                LiberaTestCapture.Save(saved, label);
                Object.DestroyImmediate(saved);
                var preview = new Texture2D(width, height, TextureFormat.RGBA32, false);
                var scaled = new Color[pixels.Length];
                for (var i = 0; i < pixels.Length; i++) scaled[i] = quarter[i].gamma;
                preview.SetPixels(scaled);
                preview.Apply();
                File.WriteAllBytes(Path.Combine(Directory.GetParent(Application.dataPath).FullName, label + ".png"), preview.EncodeToPNG());
                Object.DestroyImmediate(preview);
                Object.DestroyImmediate(image);
                return pixels;
            }
            finally
            {
                camera.targetTexture = null;
                camera.allowHDR = allowHdr;
                RenderTexture.active = previous;
                Object.DestroyImmediate(target);
            }
        }

        // The mean colour of the pixels in columns [x0, x1) that differ from the ground (black when none do).
        internal static Color MeanDifferent(Texture2D image, int x0, int x1, Color ground)
        {
            var sum = Color.clear;
            var n = 0;
            for (var y = 0; y < image.height; y++)
                for (var x = Math.Max(0, x0); x < Math.Min(image.width, x1); x++)
                {
                    var colour = image.GetPixel(x, y);
                    if (Math.Abs(colour.r - ground.r) + Math.Abs(colour.g - ground.g) + Math.Abs(colour.b - ground.b) < .15f) continue;
                    sum += colour;
                    n++;
                }
            return n == 0 ? Color.black : sum / n;
        }

        // Pixels in columns [x0, x1) that differ from the ground: count, principal-axis angle (degrees) and elongation.
        internal static (int Count, double Angle, double Elongation) Footprint(Texture2D image, int x0, int x1, Color ground)
        {
            double n = 0, sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
            for (var y = 0; y < image.height; y++)
                for (var x = Math.Max(0, x0); x < Math.Min(image.width, x1); x++)
                {
                    var colour = image.GetPixel(x, y);
                    if (Math.Abs(colour.r - ground.r) + Math.Abs(colour.g - ground.g) + Math.Abs(colour.b - ground.b) < .15f) continue;
                    n++; sx += x; sy += y; sxx += x * (double)x; syy += y * (double)y; sxy += x * (double)y;
                }
            if (n == 0) return (0, 0, 0);
            var (mx, my) = (sx / n, sy / n);
            var (cxx, cyy, cxy) = (sxx / n - mx * mx, syy / n - my * my, sxy / n - mx * my);
            var spread = Math.Sqrt(Math.Max((cxx - cyy) * (cxx - cyy) / 4 + cxy * cxy, 0));
            var longAxis = (cxx + cyy) / 2 + spread;
            var shortAxis = Math.Max((cxx + cyy) / 2 - spread, 1e-6);
            return ((int)n, .5 * Math.Atan2(2 * cxy, cxx - cyy) * 180 / Math.PI, Math.Sqrt(longAxis / shortAxis));
        }
    }
}
