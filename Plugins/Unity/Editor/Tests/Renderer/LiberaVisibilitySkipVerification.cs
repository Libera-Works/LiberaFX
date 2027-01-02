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
    /// count grows; looking back they build again, and the first picture has them at their new place (#485); SkipUnseenDraws = false always builds. Exits the Editor (0 = pass).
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
            LiberaVerification.End(failure == null ? 0 : 1);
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
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject("Visibility skip");
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxEffect>();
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
                Require(component.Statistics.Instances == 2, $"in view: two sprites are drawn, and {component.Statistics.Instances} told.");

                cameraObject.transform.LookAt(new Vector3(0, 0.3f, -20));
                Frames(8);
                var away = Counts();
                Debug.Log($"VISIBILITY out of view: built {away.built}, skipped {away.skipped}, skipping {away.skipping} ({States()})");
                Require(away.skipped - now.skipped >= 8, "out of view: the skip count must increase.");
                Require(component.Statistics.Instances == 0, $"out of view: nothing is drawn, and {component.Statistics.Instances} told.");
                Require(away.skipping == 2 && States().Contains("skipped (not visible)"), "out of view: both cards skipped (not visible).");

                cameraObject.transform.LookAt(Vector3.zero);
                Frames(3);
                var back = Counts();
                Debug.Log($"VISIBILITY back in view: built {back.built}, skipped {back.skipped} ({States()})");
                Require(back.skipping == 0 && back.built - away.built >= 4, "back in view: the cards must build again.");

                // #485: the first picture after the camera is back shows the cards where they are now, also when the effect stands still.
                Vector2 Middle()
                {
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                    var before = RenderTexture.active;
                    RenderTexture.active = target;
                    var picture = new Texture2D(target.width, target.height, TextureFormat.RGBA32, false);
                    picture.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
                    RenderTexture.active = before;
                    var (sum, count) = (Vector2.zero, 0);
                    var pixels = picture.GetPixels32();
                    for (var index = 0; index < pixels.Length; ++index)
                    {
                        // The green quad: the camera's own background is not green.
                        if (pixels[index].g < 128 || pixels[index].r > 100 || pixels[index].b > 100) continue;
                        sum += new Vector2(index % target.width, index / target.width);
                        ++count;
                    }
                    Object.DestroyImmediate(picture);
                    Require(count > 8, "the green card is not in the picture.");
                    return sum / count;
                }
                foreach (var still in new[] { false, true })
                {
                    owner.transform.position = Vector3.zero;
                    Frames(3);
                    var old = Middle();
                    cameraObject.transform.LookAt(new Vector3(0, 0.3f, -20));
                    Frames(4);
                    owner.transform.position = new Vector3(0.6f, 0, 0);
                    if (still) Frames(1); // the last step of an effect that is paused then: no step comes before the next picture
                    Require(States().Contains("skipped (not visible)"), "the cards must be skipped before the camera turns back.");
                    cameraObject.transform.LookAt(Vector3.zero);
                    if (!still)
                    {
                        time += 1 / 60d;
                        Require(component.AdvancePreview(time) == NativeResult.Ok, "advance failed: " + component.LastError);
                    }
                    var first = Middle();
                    Frames(3);
                    var right = Middle();
                    Debug.Log($"VISIBILITY first picture back in view (still: {still}): green card at {first}, then {right}, before {old}");
                    Require((right - old).magnitude > 1, "the effect must have moved in the picture.");
                    Require((first - right).magnitude < 0.25f, "the first picture back in view shows the card at an old place.");
                }
                owner.transform.position = Vector3.zero;
                Frames(3);
                back = Counts();

                component.SkipUnseenDraws = false;
                cameraObject.transform.LookAt(new Vector3(0, 0.3f, -20));
                Frames(6);
                var forced = Counts();
                Require(forced.skipped == back.skipped && forced.built - back.built == 12, "switch off: always build.");
                Object.DestroyImmediate(owner);
                Ribbon(directory, camera, target);
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                var wrong = string.Join(" ", new[] { "draw-order.lfxp", "per-view-chain-ribbon.lfxp" }.Select(file => OneFrame(directory, file, camera, target)));
                Require(string.IsNullOrWhiteSpace(wrong), wrong);
            }
            finally
            {
                target.Release();
                Object.DestroyImmediate(target);
            }
        }

        // #487: a CPU ribbon (a Chain that faces the camera, with a Render Graph) builds no strip while no camera sees it. The first
        // picture back in view is the one of an effect that never skips: the topology went on, and nothing old is drawn.
        static void Ribbon(string directory, Camera camera, RenderTexture target)
        {
            var bytes = File.ReadAllBytes(Path.Combine(directory, "per-view-chain-ribbon.lfxp"));
            Color32[] Run(bool skip, bool still)
            {
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Unseen ribbon");
                owner.SetActive(false);
                var component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, "ribbon: configuration failed.");
                component.Seed = 7;
                component.SkipUnseenDraws = skip;
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, "per-view-chain-ribbon.lfxp does not play: " + component.LastError);
                var time = 0d;
                void Advance()
                {
                    time += 1 / 60d;
                    Require(component.AdvancePreview(time) == NativeResult.Ok, "ribbon: advance failed: " + component.LastError);
                }
                Color32[] Picture()
                {
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                    var before = RenderTexture.active;
                    RenderTexture.active = target;
                    var picture = new Texture2D(target.width, target.height, TextureFormat.RGBA32, false);
                    picture.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
                    RenderTexture.active = before;
                    var pixels = picture.GetPixels32();
                    Object.DestroyImmediate(picture);
                    return pixels;
                }
                string State() => component.InspectDrawVisibility().Single(entry => entry.kind == "cpuRibbon").StateText;
                camera.transform.position = new Vector3(3, 0.3f, -6);
                camera.transform.LookAt(Vector3.zero);
                for (var index = 0; index < 20; ++index) { Advance(); Picture(); }
                Require(State() == "drawn", "ribbon in view: " + State());
                camera.transform.LookAt(new Vector3(3, 0.3f, -20));
                for (var index = 0; index < 6; ++index) { Advance(); Picture(); }
                Require(State().StartsWith("skipped") == skip, $"ribbon out of view, skip {skip}: " + State());
                // From elsewhere, so the strip built last would be an old one. The strip of a paused effect faces the camera of its last update.
                if (!still) camera.transform.position = new Vector3(5, 4, -4);
                camera.transform.LookAt(Vector3.zero);
                if (!still) Advance();
                var first = Picture();
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
                return first;
            }
            foreach (var still in new[] { false, true })
            {
                var (skipped, right) = (Run(true, still), Run(false, still));
                var empty = right[0];
                var drawn = right.Count(pixel => pixel.r != empty.r || pixel.g != empty.g || pixel.b != empty.b);
                var other = Enumerable.Range(0, right.Length).Count(index => !right[index].Equals(skipped[index]));
                Debug.Log($"VISIBILITY ribbon, first picture back in view (still: {still}): {drawn} pixels of it, {other} differ");
                Require(drawn > 20, "ribbon: it is not in the picture.");
                Require(other == 0, "ribbon: the first picture back in view is not the strip of this frame.");
            }
        }

        // #485: a card that no camera has seen for some frames is built for the first camera that draws it. A tool can render more
        // than one view before the next update: the same camera moved elsewhere, or a second one rendered by hand. Each picture is
        // the one of an effect that never skips and was updated for that view.
        static string OneFrame(string directory, string file, Camera camera, RenderTexture target)
        {
            var bytes = File.ReadAllBytes(Path.Combine(directory, file));
            var (above, side) = (new Vector3(0.5f, 7, -0.5f), new Vector3(2, 0.5f, -7));
            void Place(Camera eye, Vector3 at)
            {
                eye.transform.position = at;
                eye.transform.LookAt(Vector3.zero);
            }
            Color32[] Picture(Camera eye)
            {
                eye.targetTexture = target;
                eye.Render();
                eye.targetTexture = null;
                var before = RenderTexture.active;
                RenderTexture.active = target;
                var picture = new Texture2D(target.width, target.height, TextureFormat.RGBA32, false);
                picture.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
                RenderTexture.active = before;
                var pixels = picture.GetPixels32();
                Object.DestroyImmediate(picture);
                return pixels;
            }
            Color32[] Run(bool skip, Func<Color32[]> pictures)
            {
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Two views in one frame");
                owner.SetActive(false);
                var component = owner.AddComponent<LiberaFxEffect>();
                Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, file + ": configuration failed.");
                component.Seed = 7;
                component.SkipUnseenDraws = skip;
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, file + " does not play: " + component.LastError);
                for (var index = 1; index <= 20; ++index)
                    Require(component.AdvancePreview(index / 60d) == NativeResult.Ok, file + ": advance failed: " + component.LastError);
                Require(component.InspectDrawVisibility().Any(entry => entry.StateText.StartsWith("skipped")) == skip, file + ": skipped before the first picture.");
                var last = pictures();
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
                return last;
            }
            var second = new GameObject("Second camera").AddComponent<Camera>();
            second.CopyFrom(camera);
            second.enabled = false;
            try
            {
                Place(camera, side);
                var right = Run(false, () => Picture(camera));
                Place(camera, above);
                var moved = Run(true, () => { Picture(camera); Place(camera, side); return Picture(camera); });
                Place(camera, above);
                Place(second, side);
                var other = Run(true, () => { Picture(camera); return Picture(second); });
                var drawn = right.Count(pixel => !pixel.Equals(right[0]));
                int Differ(Color32[] picture) => Enumerable.Range(0, right.Length).Count(index => !right[index].Equals(picture[index]));
                Debug.Log($"VISIBILITY two views in one frame, {file}: {drawn} pixels, {Differ(moved)} differ for the moved camera, {Differ(other)} for a second one");
                Require(drawn > 20, file + ": it is not in the picture.");
                return (Differ(moved) == 0 ? "" : file + ": a camera that moved in the frame draws the card as built for its first place. ") +
                    (Differ(other) == 0 ? "" : file + ": a second camera of the frame draws the card as built for the first.");
            }
            finally { Object.DestroyImmediate(second.gameObject); }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
