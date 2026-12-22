using System;
using System.Collections.Generic;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #128 per-view drawing (docs/design/camera-views.md "Drawing per view"). Fixtures: CommentImageSmokeTests
    /// --draw-order-fixtures DIR (DrawOrderTests.WriteRenderViewFixtures); LIBERAFX_DRAW_ORDER_FIXTURES=DIR.
    /// render-view-game.lfxp (red / green quads, Render View Game) and render-view-minimap.lfxp (blue / yellow, "Minimap")
    /// play at one owner. Two cameras at the same place: the untagged Main Camera must show red / green and no blue /
    /// yellow; a camera with LiberaFxRenderViews { "Minimap" } the opposite. Also checks the filter rules (untagged =
    /// Game, a list draws exactly its names, a SetCameraView mapping adds the view) and the scope's Render View.
    /// LIBERAFX_RENDER_VIEW_ARTIFACTS keeps the captures. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaRenderViewVerification
    {
        const int Width = 320, Height = 240, MinimumPixels = 20;
        static readonly List<string> failures = new List<string>();

        public static void Run()
        {
            Exception failure = null;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("Render views FAILED: " + failure);
            else Debug.Log("PASS: Unity draws each scope only into the cameras that draw its Render View");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            byte[] Package(string name)
            {
                var path = Path.Combine(directory, name + ".lfxp");
                Require(File.Exists(path), "Missing fixture " + path);
                return File.ReadAllBytes(path);
            }
            var game = Package("render-view-game");
            var minimap = Package("render-view-minimap");

            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var main = MakeCamera("Main Camera");
            main.gameObject.tag = "MainCamera";
            var tagged = MakeCamera("Minimap Camera");
            var views = tagged.gameObject.AddComponent<LiberaFxRenderViews>();
            views.Views = new[] { "Minimap" };
            var other = MakeCamera("Other Camera");

            // The filter rules (LbRenderViews.h).
            Check(LiberaFxRenderViewFilter.Draws(main, "Game") && !LiberaFxRenderViewFilter.Draws(main, "Minimap"),
                "An untagged camera draws Game only.");
            Check(LiberaFxRenderViewFilter.Draws(tagged, "Minimap") && !LiberaFxRenderViewFilter.Draws(tagged, "Game"),
                "A camera listing Minimap draws exactly Minimap.");
            Check(LiberaFxRenderViewFilter.CameraFor("Minimap", main) == tagged && LiberaFxRenderViewFilter.CameraFor("Game", main) == main,
                "A Minimap scope evaluates for the camera that draws Minimap; Game for its own camera.");

            var gameCopy = Play("Game copy", game);
            var minimapCopy = Play("Minimap copy", minimap);
            Check(gameCopy.RootRenderView == "Game" && minimapCopy.RootRenderView == "Minimap",
                "The root scopes read their Render View: " + gameCopy.RootRenderView + ", " + minimapCopy.RootRenderView);
            // Look from the Near side as LiberaDrawOrderVerification does, then advance once more for the new view.
            var axis = NearToFar(gameCopy);
            var target = axis * 1.5f;
            foreach (var camera in new[] { main, tagged })
            {
                camera.transform.position = target - axis * 10;
                camera.transform.LookAt(target);
            }
            foreach (var copy in new[] { gameCopy, minimapCopy })
                Require(copy.AdvancePreview(4 / 60d) == NativeResult.Ok, copy.name + ": advance failed: " + copy.LastError);
            gameCopy.SetCameraView("Closeup", other);
            Check(LiberaFxRenderViewFilter.Draws(other, "Closeup") && !LiberaFxRenderViewFilter.Draws(other, "Game"),
                "A camera an effect maps with SetCameraView draws that view.");
            gameCopy.SetCameraView("Closeup", null);
            Check(LiberaFxRenderViewFilter.Draws(other, "Game"), "Removing the mapping makes the camera untagged again.");
            Object.DestroyImmediate(other.gameObject);

            var pipelines = new List<(string name, RenderPipelineAsset asset)> { ("builtin", null) };
            foreach (var (pipeline, asset) in pipelines)
            {
                GraphicsSettings.defaultRenderPipeline = asset;
                var mainImage = Capture(main);
                var taggedImage = Capture(tagged);
                var (red, green, blue, yellow) = Count(mainImage);
                Check(red + green > MinimumPixels && blue + yellow == 0,
                    $"{pipeline}: the untagged camera shows the Game scope only (red {red} green {green} blue {blue} yellow {yellow}).");
                (red, green, blue, yellow) = Count(taggedImage);
                Check(blue + yellow > MinimumPixels && red + green == 0,
                    $"{pipeline}: the Minimap camera shows the Minimap scope only (red {red} green {green} blue {blue} yellow {yellow}).");
                var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_RENDER_VIEW_ARTIFACTS");
                if (!string.IsNullOrEmpty(artifacts))
                {
                    Directory.CreateDirectory(artifacts);
                    File.WriteAllBytes(Path.Combine(artifacts, pipeline + ".game.png"), mainImage.EncodeToPNG());
                    File.WriteAllBytes(Path.Combine(artifacts, pipeline + ".minimap.png"), taggedImage.EncodeToPNG());
                }
                Object.DestroyImmediate(mainImage);
                Object.DestroyImmediate(taggedImage);
            }
            GraphicsSettings.defaultRenderPipeline = null;
            gameCopy.Stop();
            minimapCopy.Stop();
        }

        // Both cameras look at the owner from the side the fixtures' sprites face (draw-order fixtures: the quads sit
        // 1 m in front of and behind the owner along the effect's forward axis, and face the camera).
        static Camera MakeCamera(string name)
        {
            var camera = new GameObject(name).AddComponent<Camera>();
            camera.fieldOfView = 40;
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.aspect = (float)Width / Height;
            camera.transform.position = new Vector3(0, 0, -10);
            camera.transform.LookAt(Vector3.zero);
            return camera;
        }

        static LiberaFxSpawnableComponent Play(string name, byte[] package)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(package);
            var gameObject = new GameObject(name);
            gameObject.SetActive(false);
            var component = gameObject.AddComponent<LiberaFxSpawnableComponent>();
            Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, name + ": configuration failed.");
            gameObject.SetActive(true);
            Require(component.Play() == NativeResult.Ok, name + " does not play: " + component.LastError);
            for (var frame = 1; frame <= 3; ++frame)
                Require(component.AdvancePreview(frame / 60d) == NativeResult.Ok, name + ": advance failed: " + component.LastError);
            return component;
        }

        // The unit direction from the Near sprite (stack 0) to the Far one (stack 1), from their uploaded rows.
        static Vector3 NearToFar(LiberaFxSpawnableComponent copy)
        {
            var renderers = copy.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics;
            Require(renderers != null && renderers.Count == 2, copy.name + ": expected two CPU sprite renderers.");
            var centers = new Vector3[2];
            foreach (var renderer in renderers)
            {
                renderer.ReadInstancesForDiagnostics(out var rows, out _);
                Require(rows.Length >= 4 && (renderer.Sort.order == 0 || renderer.Sort.order == 1), copy.name + ": unexpected sprite.");
                centers[renderer.Sort.order] = new Vector3(rows[0].w, rows[1].w, rows[2].w);
            }
            var axis = (centers[1] - centers[0]).normalized;
            Require(axis != Vector3.zero, copy.name + ": the Near and Far sprites coincide.");
            return axis;
        }

        static (int red, int green, int blue, int yellow) Count(Texture2D image)
        {
            int red = 0, green = 0, blue = 0, yellow = 0;
            foreach (var pixel in image.GetPixels())
            {
                bool High(float value) => value > 0.5f;
                bool Low(float value) => value < 0.25f;
                if (High(pixel.r) && Low(pixel.g) && Low(pixel.b)) red++;
                else if (Low(pixel.r) && High(pixel.g) && Low(pixel.b)) green++;
                else if (Low(pixel.r) && Low(pixel.g) && High(pixel.b)) blue++;
                // Yellow needs both channels near full: the edge where the green Far quad blends over the red Near
                // one is about (0.73, 0.73, 0) after sRGB encoding and must not count as a Minimap quad.
                else if (pixel.r > 0.9f && pixel.g > 0.9f && Low(pixel.b)) yellow++;
            }
            return (red, green, blue, yellow);
        }

        static Texture2D Capture(Camera camera)
        {
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
            var image = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                if (GraphicsSettings.currentRenderPipeline != null)
                {
                    var request = new RenderPipeline.StandardRequest { destination = target };
                    Require(RenderPipeline.SupportsRenderRequest(camera, request), "The pipeline does not take a standard render request.");
                    RenderPipeline.SubmitRenderRequest(camera, request);
                }
                else
                {
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                }
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                image.Apply();
                LiberaTestCapture.Save(image, "image");
                return image;
            }
            finally
            {
                RenderTexture.active = previous;
                target.Release();
                Object.DestroyImmediate(target);
            }
        }

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
