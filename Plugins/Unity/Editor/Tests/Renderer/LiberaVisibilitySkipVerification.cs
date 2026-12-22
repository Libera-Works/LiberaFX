using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #135 visibility skip (docs/design/sort-order.md §4) in the built-in pipeline. draw-order.lfxp
    /// (LIBERAFX_DRAW_ORDER_FIXTURES) has two Direct Draw sprites (CPU sprite cards). Each frame advances the effect and
    /// renders the camera; the camera hook marks a card seen when its culling box is in the frustum. Looking at the
    /// owner the cards build every frame; looking away they are "skipped (not visible)" after 2 frames and the skip
    /// count grows; looking back they build again; SkipUnseenDraws = false always builds. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaVisibilitySkipVerification
    {
        public static void Run()
        {
            Exception failure = null;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("Visibility skip FAILED: " + failure);
            else Debug.Log("PASS: Unity skips render data of CPU particle cards no camera saw and resumes when seen");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            var bytes = File.ReadAllBytes(Path.Combine(directory, "draw-order.lfxp"));
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var cameraObject = new GameObject("Main Camera") { tag = "MainCamera" };
            var camera = cameraObject.AddComponent<Camera>();
            camera.farClipPlane = 100;
            cameraObject.transform.position = new Vector3(0, 0.3f, -10);
            cameraObject.transform.LookAt(Vector3.zero);
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject("Visibility skip");
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, "configuration failed.");
            owner.SetActive(true);
            Require(component.Play() == NativeResult.Ok, "draw-order.lfxp does not play: " + component.LastError);
            var target = new RenderTexture(64, 48, 24);
            var time = 0d;
            void Frames(int count)
            {
                for (var index = 0; index < count; ++index)
                {
                    time += 1 / 60d;
                    Require(component.AdvancePreview(time) == NativeResult.Ok, "advance failed: " + component.LastError);
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                }
            }
            (ulong built, ulong skipped, uint skipping) Counts()
            {
                component.GetDrawVisibility(out var built, out var skipped, out var skipping);
                return (built, skipped, skipping);
            }
            string States() => string.Join(", ", component.InspectDrawVisibility().Select(entry => entry.kind + ":" + entry.StateText));
            try
            {
                Frames(6);
                var seen = Counts();
                Frames(4);
                var now = Counts();
                Debug.Log($"VISIBILITY in view: built {now.built}, skipped {now.skipped} ({States()})");
                Require(now.built - seen.built == 8 && now.skipped == seen.skipped, "in view: both cards must build every frame.");
                Require(States().Contains("drawn") && !States().Contains("skipped"), "in view: state drawn.");

                cameraObject.transform.LookAt(new Vector3(0, 0.3f, -20));
                Frames(8);
                var away = Counts();
                Debug.Log($"VISIBILITY out of view: built {away.built}, skipped {away.skipped}, skipping {away.skipping} ({States()})");
                Require(away.skipped - now.skipped >= 8, "out of view: the skip count must increase.");
                Require(away.skipping == 2 && States().Contains("skipped (not visible)"), "out of view: both cards skipped (not visible).");

                cameraObject.transform.LookAt(Vector3.zero);
                Frames(3);
                var back = Counts();
                Debug.Log($"VISIBILITY back in view: built {back.built}, skipped {back.skipped} ({States()})");
                Require(back.skipping == 0 && back.built - away.built >= 4, "back in view: the cards must build again.");

                component.SkipUnseenDraws = false;
                cameraObject.transform.LookAt(new Vector3(0, 0.3f, -20));
                Frames(6);
                var forced = Counts();
                Require(forced.skipped == back.skipped && forced.built - back.built == 12, "switch off: always build.");
            }
            finally
            {
                target.Release();
                Object.DestroyImmediate(target);
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
