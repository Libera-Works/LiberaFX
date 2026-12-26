using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #547: a scene whose only camera draws into a texture, as a game that shows its world on a surface of its own. Each effect
    /// is played with the same seed in front of a screen camera, then of the texture camera, and gives the same picture: billboards of CPU
    /// and GPU particles, a LOD band 30 m away, and snow that falls around the camera (Current Camera, Camera Anchor), 60 m from
    /// the effect. A texture camera beside a screen camera changes nothing: the effect keeps the screen camera, also when the other one has
    /// the greater depth. Fixtures: Tests/Fixtures/converted-effects.txt and --draw-order-fixtures. Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaTextureCameraVerification
    {
        const string Key = "LiberaTextureCameraVerification.Active", AssetPath = "Assets/LiberaTextureCameraVerification.lfxp";
        const int Size = 480, Steps = 120;

        enum Scene { Screen, Texture, Both }
        static readonly (string File, Vector3 Eye, Vector3 Look)[] Cases =
        {
            ("converted/GpuRibbonDust.unity", new Vector3(0, 1, -25), new Vector3(0, 1, 0)),
            ("draw-order/quality-lod", new Vector3(0, 0, -30), Vector3.zero),
            ("converted/CameraSnowFollow.unity", new Vector3(60, 2, 0), new Vector3(60, 2, 10)),
            ("converted/GpuCameraSnowFollow.unity", new Vector3(60, 2, 0), new Vector3(60, 2, 10))
        };

        static readonly Dictionary<Scene, Color32[]> pictures = new Dictionary<Scene, Color32[]>();
        static readonly List<string> failures = new List<string>();
        static string report;
        static int at, startFrame, tier;
        static Scene scene;
        static LiberaFxEffect effect;
        static Camera camera, other;
        static RenderTexture target, otherTarget;

        static LiberaTextureCameraVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                tier = LiberaFxQuality.Tier;
                LiberaFxQuality.Tier = 2;
                target = new RenderTexture(Size, Size, 24);
                otherTarget = new RenderTexture(64, 64, 24);
                camera = MakeCamera("Texture camera test");
                camera.tag = "MainCamera";
                other = MakeCamera("Another texture camera");
                other.targetTexture = otherTarget;
                other.depth = 10;
                other.transform.position = new Vector3(-500, 0, 0);
                report = "";
                failures.Clear();
                at = 0;
                Import();
                Begin(Scene.Screen);
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static Camera MakeCamera(string name)
        {
            var made = new GameObject(name).AddComponent<Camera>();
            made.clearFlags = CameraClearFlags.SolidColor;
            made.backgroundColor = Color.black;
            made.aspect = 1;
            made.fieldOfView = 60;
            return made;
        }

        static void Import()
        {
            var root = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_TEXTURE_CAMERA_FIXTURES");
            Require(!string.IsNullOrEmpty(root) && Directory.Exists(root), "Set LIBERAFX_UNITY_TEXTURE_CAMERA_FIXTURES.");
            File.Copy(Path.Combine(root, Cases[at].File + ".lfxp"), AssetPath, true);
            AssetDatabase.ImportAsset(AssetPath, ImportAssetOptions.ForceSynchronousImport);
            camera.transform.position = Cases[at].Eye;
            camera.transform.LookAt(Cases[at].Look);
        }

        static void Begin(Scene next)
        {
            scene = next;
            camera.targetTexture = scene == Scene.Texture ? target : null;
            other.enabled = scene == Scene.Both;
            var asset = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>(AssetPath);
            Require(asset, Cases[at].File + " did not import.");
            var owner = new GameObject("Texture camera effect");
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, null) == NativeResult.Ok, "Configure: " + effect.LastError);
            effect.Seed = 7;
            effect.SkipUnseenDraws = false;
            owner.SetActive(true);
            LiberaFxLodViews.Redecide();
            Require(effect.Play() == NativeResult.Ok, "Play " + Cases[at].File + ": " + effect.LastError);
            startFrame = Time.frameCount;
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount < startFrame + Steps) return;
                var name = Path.GetFileName(Cases[at].File).Replace(".unity", "");
                if (!string.IsNullOrEmpty(effect.LastError)) failures.Add($"{name}, {scene}: {effect.LastError}");
                pictures[scene] = Picture($"{name}-{scene}");
                Object.DestroyImmediate(effect.gameObject);
                if (scene != Scene.Both)
                {
                    Begin(scene + 1);
                    return;
                }
                var wanted = pictures[Scene.Screen];
                var lit = wanted.Count(Lit);
                report += $"{name}: {lit} pixels lit before a screen camera";
                if (lit < 60) failures.Add($"{name}: the effect is not seen by a screen camera ({lit} pixels).");
                foreach (var one in new[] { Scene.Texture, Scene.Both })
                {
                    var differ = pictures[one].Where((pixel, index) => Math.Abs(pixel.r - wanted[index].r) > 8 || Math.Abs(pixel.g - wanted[index].g) > 8 ||
                        Math.Abs(pixel.b - wanted[index].b) > 8).Count();
                    report += $"; {one}: {pictures[one].Count(Lit)} lit, {differ} differ";
                    if (differ > lit / 50) failures.Add($"{name}, {one}: {differ} pixels differ from the picture of a screen camera, which has {lit}.");
                }
                report += "\n";
                if (++at < Cases.Length)
                {
                    Import();
                    Begin(Scene.Screen);
                }
                else Finish(failures.Count == 0 ? null : new InvalidOperationException(string.Join("\n", failures)));
            }
            catch (Exception error) { Finish(error); }
        }

        static bool Lit(Color32 pixel) => Math.Max(pixel.r, Math.Max(pixel.g, pixel.b)) > 20;

        static Color32[] Picture(string label)
        {
            var before = camera.targetTexture;
            var active = RenderTexture.active;
            var pixels = new Texture2D(Size, Size, TextureFormat.RGBA32, false);
            try
            {
                camera.targetTexture = target;
                camera.Render();
                RenderTexture.active = target;
                pixels.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
                pixels.Apply();
                LiberaTestCapture.Save(pixels, label);
                return pixels.GetPixels32();
            }
            finally
            {
                camera.targetTexture = before;
                RenderTexture.active = active;
                Object.DestroyImmediate(pixels);
            }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Check;
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            LiberaFxQuality.Tier = tier;
            AssetDatabase.DeleteAsset(AssetPath);
            Debug.Log("TEXTURE CAMERA\n" + report);
            if (error != null) Debug.LogError("Texture camera FAILED: " + error);
            else Debug.Log("PASS: effects find a camera that draws into a texture\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
