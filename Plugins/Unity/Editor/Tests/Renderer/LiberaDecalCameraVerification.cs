using System;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #285 the warning about a decal that reads the camera while two cameras draw it (docs/design/camera-views.md "Decals
    /// follow one camera"), in play mode: real frames, enabled cameras, no manual Render. per-view-decal.lfxp (a CPU decal that
    /// only a camera at X of at least 0 gives a size) and per-view-gpu-decal.lfxp play, first with per-view.lfxp (a sprite) beside
    /// them. One camera takes over from the other in one frame, and back: no warning, though the sprite's per-camera copies
    /// remember a camera for two more frames. Then the decals alone are drawn by both cameras: one warning, and it stays one.
    /// Fixtures: LIBERAFX_DRAW_ORDER_FIXTURES. Run LiberaFx.Unity.Editor.LiberaDecalCameraVerification.Run (no -quit); it exits
    /// the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaDecalCameraVerification
    {
        const string Key = "LiberaDecalCameraVerification.Active";
        const int Turn = 12;
        static readonly Camera[] cameras = new Camera[2];
        static RenderTexture target;
        static GameObject decal, gpuDecal, sprite;
        static int startFrame, lastFrame, warnings;

        static LiberaDecalCameraVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Require(LiberaFxDecalProjectors.Available, "This project has no URP DecalProjector: stage it with the Universal package.");
                Time.captureFramerate = 60;
                Application.logMessageReceived += Count;
                target = new RenderTexture(160, 120, 24, RenderTextureFormat.ARGB32);
                for (var index = 0; index < 2; ++index)
                {
                    var camera = cameras[index] = new GameObject("Decal camera " + index).AddComponent<Camera>();
                    camera.tag = "MainCamera"; // Camera.main is the one that is on
                    camera.targetTexture = target;
                    camera.transform.position = new Vector3(index == 0 ? 3 : -3, 4, -6);
                    camera.transform.LookAt(Vector3.zero);
                }
                cameras[1].enabled = false;
                sprite = Play("per-view.lfxp");
                decal = Play("per-view-decal.lfxp");
                gpuDecal = Play("per-view-gpu-decal.lfxp");
                startFrame = lastFrame = Time.frameCount;
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Count(string message, string stack, LogType type)
        {
            if (type == LogType.Warning && message.Contains("a Decal Renderer of")) ++warnings;
        }

        static GameObject Play(string file)
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            var bytes = File.ReadAllBytes(Path.Combine(directory, file));
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(file);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(effect.ConfigureForSession(asset, LiberaPerViewVerification.GpuBindings(bytes)) == NativeResult.Ok, file + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, file + " does not play: " + effect.LastError);
            return owner;
        }

        // Each turn lasts Turn frames of the player loop; the cameras change between two of them.
        static void Step()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                var passed = lastFrame - startFrame;
                if (passed % Turn != 0) return;
                Require(passed / Turn <= 6, "The verification went on after its last turn.");
                Debug.Log("OBS decal cameras, frame " + passed + ": " + Decals() + " CPU decal(s), warnings " + warnings);
                switch (passed / Turn)
                {
                    case 1:
                        Require(Decals() > 0 && warnings == 0, "One camera at X = 3 draws the decal, without a warning: " + State());
                        Use(false, true);
                        break;
                    case 2:
                        Require(Decals() == 0 && warnings == 0, "The other camera took over (X = -3: no size), without a warning: " + State());
                        Use(true, false);
                        break;
                    case 3:
                        Require(Decals() > 0 && warnings == 0, "The first camera is back, without a warning: " + State());
                        Object.Destroy(sprite); // from here on only the decals tell which cameras draw
                        break;
                    case 4:
                        Require(warnings == 0, "The decals alone, one camera, no warning: " + State());
                        Use(true, true);
                        break;
                    case 5:
                        Require(warnings == 1, "Two cameras in one frame: one warning: " + State());
                        break;
                    case 6:
                        Require(warnings == 1, "The warning comes once per run: " + State());
                        Finish(null);
                        break;
                }
            }
            catch (Exception error) { Finish(error); }
        }

        static void Use(bool first, bool second)
        {
            cameras[0].enabled = first;
            cameras[1].enabled = second;
        }

        static int Decals()
        {
            var shown = 0;
            foreach (var item in decal.GetComponentsInChildren<Transform>())
                if (item.name.StartsWith("Libera FX decal", StringComparison.Ordinal)) ++shown;
            return shown;
        }

        static string State() => Decals() + " decal(s), " + warnings + " warning(s).";

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            Application.logMessageReceived -= Count;
            SessionState.SetBool(Key, false);
            if (error != null) Debug.LogError("Decal cameras FAILED: " + error);
            else Debug.Log("PASS: a decal that reads the camera warns about two cameras in one frame, not about a switch");
            EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
