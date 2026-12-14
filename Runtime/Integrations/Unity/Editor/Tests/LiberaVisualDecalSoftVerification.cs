using System;
using System.Collections;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #175 box 7 visual check in Unity (URP), same expectations as Godot's visual_decal_soft_smoke and Unreal's
    /// Libera.Runtime.VisualDecalSoft (docs/design/visual-checks.md). The DecalSoftVisualCheck fixture on a gray ground:
    /// top-down, the Direct Decal (2 x 0.5 m box, default material) lies along a flat Box model of the same footprint
    /// (both turned 30 degrees about Y), and is long and narrow like it; from the side, the soft twin sprite (Depth Fade)
    /// is fainter than the hard one where they cut the ground and matches it higher up.
    /// Fixtures: LiberaFx.Tests --visual-check-fixtures DIR; set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES=DIR.
    /// Needs com.unity.render-pipelines.universal (the check builds a URP asset with a Decal renderer feature and the
    /// depth texture). Run LiberaFx.Unity.Editor.LiberaVisualDecalSoftVerification.Run (no -quit); it exits the Editor.
    /// Not registered in verifications.json yet: the decal projector is placed correctly (position, turn, size, default
    /// material) but URP draws no decal in this runtime-built pipeline (docs/design/visual-checks.md, open).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaVisualDecalSoftVerification
    {
        const string Key = "LiberaVisualDecalSoftVerification.Active";
        const int Width = 1152, Height = 648;
        static LiberaFxSpawnableComponent effect;
        static RenderPipelineAsset previousPipeline;
        static int startFrame;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "visual-decal-soft-verification.txt");

        static LiberaVisualDecalSoftVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES.");
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                var urp = CreateUrp(out var note);
                Require(urp != null, "URP with a Decal renderer feature: " + note);
                report += "URP: " + note + "\n";
                GraphicsSettings.defaultRenderPipeline = urp;
                QualitySettings.renderPipeline = urp;
                var ground = GameObject.CreatePrimitive(PrimitiveType.Plane);
                ground.transform.localScale = new Vector3(3, 1, 3);
                var renderer = ground.GetComponent<MeshRenderer>();
                var lit = new Material(Shader.Find("Universal Render Pipeline/Lit"));
                lit.SetColor("_BaseColor", new Color(.25f, .25f, .25f));
                lit.SetFloat("_Smoothness", 0);
                RenderSettings.ambientMode = AmbientMode.Flat;
                RenderSettings.ambientLight = new Color(.2f, .2f, .2f);
                renderer.sharedMaterial = lit;
                var light = new GameObject("Sun").AddComponent<Light>();
                light.type = LightType.Directional;
                light.intensity = .6f;
                light.transform.rotation = Quaternion.Euler(90, 0, 0);
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "visual-check.lfxp")));
                var owner = new GameObject("Visual check");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount < startFrame + 30) return;
                EditorApplication.update -= Check;
                var camera = new GameObject("Visual check camera").AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";

                // Top-down, orthographic.
                camera.orthographic = true;
                camera.orthographicSize = 4.5f;
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                var top = Capture(camera, "visual-top");
                var decalAt = camera.WorldToScreenPoint(World(-2.5, 0, 0)).x * Width / camera.pixelWidth;
                var markerAt = camera.WorldToScreenPoint(World(2.5, 0, 0)).x * Width / camera.pixelWidth;
                var split = (int)((decalAt + markerAt) / 2);
                var groundColor = top.GetPixel(2, 2);
                var decal = decalAt < split ? Footprint(top, 0, split, groundColor) : Footprint(top, split, Width, groundColor);
                var marker = decalAt < split ? Footprint(top, split, Width, groundColor) : Footprint(top, 0, split, groundColor);
                report += $"ground {groundColor}; decal {decal.Count} px {decal.Angle:F1} deg x{decal.Elongation:F2}; marker {marker.Count} px {marker.Angle:F1} deg x{marker.Elongation:F2}\n";
                var projectorType = Type.GetType("UnityEngine.Rendering.Universal.DecalProjector, Unity.RenderPipelines.Universal.Runtime");
                foreach (var projector in effect.GetComponentsInChildren(projectorType, true))
                {
                    var material = projectorType.GetProperty("material").GetValue(projector) as Material;
                    report += $"projector at {projector.transform.position} rot {projector.transform.eulerAngles} size {projectorType.GetProperty("size").GetValue(projector)} " +
                        $"fade {projectorType.GetProperty("fadeFactor").GetValue(projector)} active {projector.gameObject.activeInHierarchy} enabled {((Behaviour)projector).enabled} scale {projector.transform.lossyScale} material {(material ? material.shader.name : "none")}\n";
                }
                Require(decal.Count > 200, "The decal draws with the default material: " + report);
                Require(marker.Count > 200, "The marker model draws: " + report);
                Require(Math.Abs(marker.Angle) > 15 && Math.Abs(decal.Angle - marker.Angle) < 8, "The decal lies along the marker: " + report);
                Require(decal.Elongation > 2, "The decal is long and narrow like its box: " + report);

                // Side view: twin sprites cutting the ground.
                camera.orthographic = false;
                camera.fieldOfView = 60;
                camera.transform.position = World(0, 1.2, 2);
                camera.transform.LookAt(World(0, .4, -6), Vector3.up);
                var side = Capture(camera, "visual-side");
                float Lift(double x, double y)
                {
                    float Luminance(Vector3 point)
                    {
                        var screen = camera.WorldToScreenPoint(point);
                        var colour = side.GetPixel((int)(screen.x * Width / camera.pixelWidth), (int)(screen.y * Height / camera.pixelHeight));
                        return .2126f * colour.r + .7152f * colour.g + .0722f * colour.b;
                    }
                    return Luminance(World(x, y, -6)) - Luminance(World(0, y, -6));
                }
                var (nearSoft, nearHard, highSoft, highHard) = (Lift(-1.5, .03), Lift(1.5, .03), Lift(-1.5, .8), Lift(1.5, .8));
                report += $"sprite lift near ground soft {nearSoft:F3} hard {nearHard:F3}; 0.8 m up soft {highSoft:F3} hard {highHard:F3}\n";
                Require(nearHard > .05f && highHard > .05f, "The hard sprite shows: " + report);
                Require(nearSoft < .6f * nearHard, "The soft sprite fades where it meets the ground: " + report);
                Require(highSoft > .8f * highHard, "Away from the ground the soft sprite matches the hard one: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity decal lies along its marker and soft sprites fade at the ground\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static Vector3 World(double x, double y, double z)
        {
            Require(effect.ConvertEffectToWorld(SpatialValueKind.Position, new[] { x, y, z }, out var world) == NativeResult.Ok, "Effect to world: " + effect.LastError);
            return new Vector3((float)world[0], (float)world[1], (float)world[2]);
        }

        static Texture2D Capture(Camera camera, string label)
        {
            var target = new RenderTexture(Width, Height, 24);
            var previous = RenderTexture.active;
            camera.targetTexture = target;
            try
            {
                camera.Render();
                RenderTexture.active = target;
                var image = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
                image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                image.Apply();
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

        // Pixels in columns [x0, x1) that differ from the ground: count, principal-axis angle (degrees) and elongation.
        static (int Count, double Angle, double Elongation) Footprint(Texture2D image, int x0, int x1, Color ground)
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

        // URP through reflection (the Editor assembly does not reference URP): the default renderer with a Decal
        // renderer feature and the camera depth texture (soft particles read it).
        static RenderPipelineAsset CreateUrp(out string note)
        {
            note = "";
            var assetType = Type.GetType("UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset, Unity.RenderPipelines.Universal.Runtime");
            var dataBase = Type.GetType("UnityEngine.Rendering.Universal.ScriptableRendererData, Unity.RenderPipelines.Universal.Runtime");
            var decalType = Type.GetType("UnityEngine.Rendering.Universal.DecalRendererFeature, Unity.RenderPipelines.Universal.Runtime");
            if (assetType == null || dataBase == null || decalType == null) { note = "com.unity.render-pipelines.universal is not installed"; return null; }
            var create = assetType.GetMethod("Create", BindingFlags.Public | BindingFlags.Static, null, new[] { dataBase }, null);
            if (create == null) { note = "UniversalRenderPipelineAsset.Create(ScriptableRendererData) not found"; return null; }
            var asset = (RenderPipelineAsset)create.Invoke(null, new object[] { null });
            var list = assetType.GetField("m_RendererDataList", BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(asset) as Array;
            var data = list != null && list.Length > 0 ? list.GetValue(0) as ScriptableObject : null;
            if (data == null) { note = "the URP asset has no renderer data"; return null; }
            var feature = ScriptableObject.CreateInstance(decalType);
            feature.name = "Decal";
            var technique = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_DECAL_TECHNIQUE");
            var settingsField = decalType.GetField("m_Settings", BindingFlags.NonPublic | BindingFlags.Instance);
            if (!string.IsNullOrEmpty(technique) && settingsField != null)
            {
                var settings = settingsField.GetValue(feature);
                var techniqueField = settings.GetType().GetField("technique");
                techniqueField.SetValue(settings, Enum.Parse(techniqueField.FieldType, technique));
                settingsField.SetValue(feature, settings);
                note += "technique " + technique + "; ";
            }
            ((IList)dataBase.GetProperty("rendererFeatures").GetValue(data)).Add(feature);
            (dataBase.GetField("m_RendererFeatureMap", BindingFlags.NonPublic | BindingFlags.Instance)?.GetValue(data) as IList)?.Add(0L);
            dataBase.GetMethod("SetDirty", BindingFlags.Public | BindingFlags.Instance, null, Type.EmptyTypes, null)?.Invoke(data, null);
            foreach (var (name, value) in new (string, object)[] { ("msaaSampleCount", 1), ("supportsHDR", false), ("renderScale", 1f), ("supportsCameraDepthTexture", true) })
            {
                try { assetType.GetProperty(name)?.SetValue(asset, value); }
                catch (Exception error) { note += name + ": " + error.GetBaseException().Message + "; "; }
            }
            return asset;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
