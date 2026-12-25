using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #391: a decal that is off is not drawn in URP, also when nothing else in its effect has a quality or LOD setting.
    /// decal-off-{cpu,gpu}-3.lfxp: on High the decal is seen, on Low it is not, back on High it is. decal-off-{cpu,gpu}-1.lfxp: every
    /// renderer has Feature Level 1, where the decal is off, so it is never seen. A decal is a scene object and not drawn per camera, so
    /// nothing asks a camera about it. Fixtures: LiberaFx.Tests --draw-order-fixtures DIR; set LIBERAFX_DRAW_ORDER_FIXTURES=DIR.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaDecalOffVerification
    {
        const string Key = "LiberaDecalOffVerification.Active";
        const int Width = 512, Height = 256, Frames = 20;
        static readonly (string File, int Tier, bool Seen)[] Steps = new[] { "cpu", "gpu" }.SelectMany(kind => new[]
        {
            ($"decal-off-{kind}-3", 2, true), ($"decal-off-{kind}-3", 0, false), ($"decal-off-{kind}-3", 2, true), ($"decal-off-{kind}-1", 2, false)
        }).ToArray();
        static LiberaFxEffect effect;
        static Camera camera;
        static RenderPipelineAsset previousPipeline;
        static string playing, report = "";
        static readonly int[] counts = new int[Steps.Length];
        static int index, startFrame;
        static double startTime;

        static LiberaDecalOffVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            LiberaVisualScene.CreateUrp(out var note);
            SessionState.SetString(Key + ".Urp", note);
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
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                var urp = LiberaVisualScene.SavedUrp();
                Require(urp != null, "URP with a Decal renderer feature: " + SessionState.GetString(Key + ".Urp", ""));
                LiberaVisualScene.UsePipeline(urp);
                LiberaVisualScene.GroundAndSun();
                camera = new GameObject("Decal camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.orthographic = true;
                camera.orthographicSize = 3;
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                Begin();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Begin()
        {
            var step = Steps[index];
            LiberaFxQuality.Tier = step.Tier;
            if (playing != step.File)
            {
                if (effect) UnityEngine.Object.Destroy(effect.gameObject);
                playing = step.File;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
                Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, playing + ".lfxp"));
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject(playing);
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, LiberaPerViewVerification.GpuBindings(bytes)) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            }
            startFrame = Time.frameCount;
            startTime = EditorApplication.timeSinceStartup;
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount - startFrame < Frames) return;
                var step = Steps[index];
                // GPU decals are placed from a read-back, which comes some frames late.
                foreach (var gpu in effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()) gpu.FlushDecalsForVerification();
                var image = LiberaVisualScene.Capture(camera, Width, Height, $"decal-off-{index}");
                var lit = image.GetPixels32().Count(pixel => Mathf.Max(pixel.r, Mathf.Max(pixel.g, pixel.b)) > 40);
                if (step.Seen && lit == 0 && EditorApplication.timeSinceStartup - startTime < 60) return;
                counts[index] = lit;
                report += $"{step.File} at tier {step.Tier}: {lit} pixels of the decal\n";
                Debug.Log("OBS " + step.File + " at tier " + step.Tier + ": " + lit + " pixels of the decal");
                if (++index < Steps.Length) { Begin(); return; }
                EditorApplication.update -= Check;
                for (var at = 0; at < Steps.Length; ++at)
                    Require(Steps[at].Seen ? counts[at] > 200 : counts[at] == 0, $"{Steps[at].File} at tier {Steps[at].Tier} is {(Steps[at].Seen ? "" : "not ")}seen:\n{report}");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            LiberaFxQuality.Tier = -1;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            if (error != null) Debug.LogError("Decals that are off FAILED: " + error);
            else Debug.Log("PASS: a decal that is off at a quality tier or a Feature Level is not drawn\n" + report);
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
