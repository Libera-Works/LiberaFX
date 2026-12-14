using System;
using System.Collections;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #175 box 7 visual check in Unity (URP), same expectations as Godot's visual_decal_soft_smoke and Unreal's
    /// Libera.Runtime.VisualDecalSoft (docs/design/visual-checks.md). The DecalSoftVisualCheck fixture on a gray ground:
    /// top-down, the Direct Decal (2 x 0.5 m box, default material) lies along a flat Box model of the same footprint
    /// (both turned 30 degrees about Y), and is long and narrow like it; from the side, the soft twin sprite (Depth Fade)
    /// is fainter than the hard one where they cut the ground and matches it higher up, at URP render scale 1 and 0.5.
    /// The decal takes the fixture's red Color tint.
    /// Fixtures: LiberaFx.Tests --visual-check-fixtures DIR; set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES=DIR.
    /// Needs com.unity.render-pipelines.universal (the check builds a URP asset with a Decal renderer feature and the
    /// depth texture). Run LiberaFx.Unity.Editor.LiberaVisualDecalSoftVerification.Run (no -quit); it exits the Editor.
    /// Run saves the URP asset and Universal Renderer (Decal feature as a renderer sub-asset) under
    /// Assets/LiberaFxVisualCheckUrp, set up as a user would, and play mode uses them.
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
            try
            {
                var urp = LiberaVisualScene.CreateUrp(out var note);
                SessionState.SetString(Key + ".Urp", "URP: " + (urp != null ? note : "not created: " + note) + "\n");
            }
            catch (Exception error) { SessionState.SetString(Key + ".Urp", "URP: " + error.GetBaseException() + "\n"); }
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
                report += SessionState.GetString(Key + ".Urp", "");
                var urp = LiberaVisualScene.SavedUrp();
                Require(urp != null, "URP with a Decal renderer feature: " + report);
                LiberaVisualScene.UsePipeline(urp);
                LiberaVisualScene.GroundAndSun();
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
                var top = LiberaVisualScene.Capture(camera, Width, Height, "visual-top");
                var decalAt = camera.WorldToScreenPoint(World(-2.5, 0, 0)).x * Width / camera.pixelWidth;
                var markerAt = camera.WorldToScreenPoint(World(2.5, 0, 0)).x * Width / camera.pixelWidth;
                var split = (int)((decalAt + markerAt) / 2);
                var groundColor = top.GetPixel(2, 2);
                var decal = decalAt < split ? LiberaVisualScene.Footprint(top, 0, split, groundColor) : LiberaVisualScene.Footprint(top, split, Width, groundColor);
                var marker = decalAt < split ? LiberaVisualScene.Footprint(top, split, Width, groundColor) : LiberaVisualScene.Footprint(top, 0, split, groundColor);
                report += $"ground {groundColor}; decal {decal.Count} px {decal.Angle:F1} deg x{decal.Elongation:F2}; marker {marker.Count} px {marker.Angle:F1} deg x{marker.Elongation:F2}\n";
                var projectorType = Type.GetType("UnityEngine.Rendering.Universal.DecalProjector, Unity.RenderPipelines.Universal.Runtime");
                foreach (var projector in effect.GetComponentsInChildren(projectorType, true))
                {
                    var material = projectorType.GetProperty("material").GetValue(projector) as Material;
                    report += $"projector at {projector.transform.position} rot {projector.transform.eulerAngles} size {projectorType.GetProperty("size").GetValue(projector)} " +
                        $"fade {projectorType.GetProperty("fadeFactor").GetValue(projector)} angles {projectorType.GetProperty("startAngleFade").GetValue(projector)}..{projectorType.GetProperty("endAngleFade").GetValue(projector)} pivot {projectorType.GetProperty("pivot").GetValue(projector)} scaleMode {projectorType.GetProperty("scaleMode").GetValue(projector)} draw {projectorType.GetProperty("drawDistance").GetValue(projector)} layer {projector.gameObject.layer} mask {projectorType.GetProperty("renderingLayerMask")?.GetValue(projector)} valid {projectorType.GetMethod("IsValid").Invoke(projector, null)} active {projector.gameObject.activeInHierarchy} enabled {((Behaviour)projector).enabled} scale {projector.transform.lossyScale} material {(material ? material.shader.name : "none")} flags {projector.gameObject.hideFlags}\n";
                    // URP skips projectors whose GameObject carries DontSaveInEditor (the decal is placed but not drawn).
                    Require((projector.gameObject.hideFlags & HideFlags.DontSaveInEditor) == 0, "A play-mode projector is not DontSaveInEditor: " + report);
                }
                Require(decal.Count > 200, "The decal draws with the default material: " + report);
                Require(marker.Count > 200, "The marker model draws: " + report);
                Require(Math.Abs(marker.Angle) > 15 && Math.Abs(decal.Angle - marker.Angle) < 8, "The decal lies along the marker: " + report);
                Require(decal.Elongation > 2, "The decal is long and narrow like its box: " + report);
                // The fixture tints the decal red (1, 0.1, 0.1): Color's RGB reaches the decal.
                var tint = decalAt < split ? LiberaVisualScene.MeanDifferent(top, 0, split, groundColor) : LiberaVisualScene.MeanDifferent(top, split, Width, groundColor);
                report += $"decal mean colour {tint}\n";
                Require(tint.r > .3f && tint.r > 3 * tint.g && tint.r > 3 * tint.b, "The decal takes Color's red tint: " + report);

                // Side view: twin sprites cutting the ground.
                camera.orthographic = false;
                camera.fieldOfView = 60;
                camera.transform.position = World(0, 1.2, 2);
                camera.transform.LookAt(World(0, .4, -6), Vector3.up);
                // The same view at URP render scale 1 and 0.5 (the camera renders at half size and is upscaled):
                // the soft sprite reads the depth at its own pixel either way.
                var renderScale = GraphicsSettings.currentRenderPipeline.GetType().GetProperty("renderScale");
                foreach (var scale in new[] { 1f, .5f })
                {
                    renderScale?.SetValue(GraphicsSettings.currentRenderPipeline, scale);
                    var side = LiberaVisualScene.Capture(camera, Width, Height, scale == 1 ? "visual-side" : "visual-side-half");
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
                    report += $"render scale {scale}: sprite lift near ground soft {nearSoft:F3} hard {nearHard:F3}; 0.8 m up soft {highSoft:F3} hard {highHard:F3}\n";
                    Require(renderScale != null || scale == 1, "The URP asset has a render scale: " + report);
                    Require(nearHard > .05f && highHard > .05f, "The hard sprite shows: " + report);
                    Require(nearSoft < .6f * nearHard, "The soft sprite fades where it meets the ground: " + report);
                    Require(highSoft > .8f * highHard, "Away from the ground the soft sprite matches the hard one: " + report);
                }
                renderScale?.SetValue(GraphicsSettings.currentRenderPipeline, 1f);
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
