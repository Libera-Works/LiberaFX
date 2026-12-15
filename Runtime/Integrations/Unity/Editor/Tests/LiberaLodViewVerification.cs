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
    /// #146/#185 quality and LOD per view (docs/design/quality-lod.md §3.5). Fixture: CommentImageSmokeTests
    /// --draw-order-fixtures DIR (DrawOrderTests.QualityLod.cs); LIBERAFX_DRAW_ORDER_FIXTURES=DIR. quality-lod.lfxp has three
    /// 1 m sprites: red "All" (every tier and distance), green "High" (Medium and up), blue "Near" (High and up, band 0,
    /// nearer than 20 m). Two cameras look at the owner from 5 m and 30 m in one scene, one shared simulation. At High the
    /// near camera shows red, green and blue and the far one red and green; at Low both show red only. Also checks the
    /// band rule (Core's libera_lod_band_for with hysteresis). LIBERAFX_LOD_VIEW_ARTIFACTS keeps the captures. Exits the
    /// Editor (0 = pass).
    /// </summary>
    public static class LiberaLodViewVerification
    {
        const int Width = 320, Height = 240, MinimumPixels = 20;
        static readonly List<string> failures = new List<string>();

        public static void Run()
        {
            Exception failure = null;
            var tier = LiberaFxQuality.Tier;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            finally { LiberaFxQuality.Tier = tier; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("LOD views FAILED: " + failure);
            else Debug.Log("PASS: Unity draws each card only in the cameras whose quality tier and LOD band include it");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        static int BandFor(double[] bands, double distance, int previous, double hysteresis) =>
            LiberaFxLodViews.BandFor(bands, distance, previous, hysteresis);

        static void Verify()
        {
            // Core's band rule as Unity calls it: first decision without hysteresis, then a margin around each border.
            var borders = new[] { 20.0 };
            Check(BandFor(borders, 5, -2, 0.1) == 0 && BandFor(borders, 30, -2, 0.1) == -1, "Bands: 5 m is band 0, 30 m beyond.");
            Check(BandFor(borders, 21, 0, 0.1) == 0 && BandFor(borders, 23, 0, 0.1) == -1, "Hysteresis: farther only past 22 m.");
            Check(BandFor(borders, 19, -1, 0.1) == -1 && BandFor(borders, 17, -1, 0.1) == 0, "Hysteresis: nearer only below 18 m.");

            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            var path = Path.Combine(directory, "quality-lod.lfxp");
            Require(File.Exists(path), "Missing fixture " + path);

            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            LiberaFxLodViews.Reset();
            var near = MakeCamera("Near Camera", 5);
            near.gameObject.tag = "MainCamera";
            var far = MakeCamera("Far Camera", 30);
            var copy = Play("Quality LOD", File.ReadAllBytes(path));
            var renderers = copy.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics;
            Require(renderers != null && renderers.Count == 3, "Expected three CPU sprite renderers.");
            var limited = 0;
            foreach (var renderer in renderers)
                if (renderer.Sort.lod != null && renderer.Sort.lodEntry >= 0) limited++;
            Check(limited == 2, "Two of the three cards carry a quality / LOD entry (found " + limited + ").");

            var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_LOD_VIEW_ARTIFACTS");
            var time = 5 / 60d; // preview time only moves forward
            foreach (var (tier, name) in new[] { (2, "high"), (0, "low") })
            {
                LiberaFxQuality.Tier = tier;
                Require(copy.AdvancePreview(time += 1) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                var nearImage = Capture(near);
                var farImage = Capture(far);
                var (red, green, blue) = Count(nearImage);
                var (farRed, farGreen, farBlue) = Count(farImage);
                if (tier == 2)
                {
                    Check(red > MinimumPixels && green > MinimumPixels && blue > MinimumPixels,
                        $"High, 5 m: red, green and blue draw (red {red} green {green} blue {blue}).");
                    Check(farRed > MinimumPixels && farGreen > MinimumPixels && farBlue == 0,
                        $"High, 30 m: red and green draw, blue does not (red {farRed} green {farGreen} blue {farBlue}).");
                }
                else
                {
                    Check(red > MinimumPixels && green == 0 && blue == 0,
                        $"Low, 5 m: only red draws (red {red} green {green} blue {blue}).");
                    Check(farRed > MinimumPixels && farGreen == 0 && farBlue == 0,
                        $"Low, 30 m: only red draws (red {farRed} green {farGreen} blue {farBlue}).");
                }
                if (!string.IsNullOrEmpty(artifacts))
                {
                    Directory.CreateDirectory(artifacts);
                    File.WriteAllBytes(Path.Combine(artifacts, name + ".near.png"), nearImage.EncodeToPNG());
                    File.WriteAllBytes(Path.Combine(artifacts, name + ".far.png"), farImage.EncodeToPNG());
                }
                Object.DestroyImmediate(nearImage);
                Object.DestroyImmediate(farImage);
            }
            // #146/#185 the editor's LOD distance preview: at 30 m the 5 m camera draws like the far one; cleared, blue is back.
            LiberaFxQuality.Tier = 2;
            try
            {
                foreach (var distance in new[] { 30.0, -1.0 })
                {
                    LiberaFxLodViews.DistanceOverride = distance;
                    Require(copy.AdvancePreview(time += 1) == NativeResult.Ok, "Advance failed: " + copy.LastError);
                    var image = Capture(near);
                    var (red, green, blue) = Count(image);
                    if (distance > 0)
                        Check(red > MinimumPixels && green > MinimumPixels && blue == 0,
                            $"High, 5 m camera, LOD distance 30 m: red and green draw, blue does not (red {red} green {green} blue {blue}).");
                    else
                        Check(blue > MinimumPixels, $"High, 5 m camera, LOD distance cleared: blue draws again (blue {blue}).");
                    if (!string.IsNullOrEmpty(artifacts))
                        File.WriteAllBytes(Path.Combine(artifacts, (distance > 0 ? "override30" : "override-auto") + ".near.png"), image.EncodeToPNG());
                    Object.DestroyImmediate(image);
                }
            }
            finally { LiberaFxLodViews.DistanceOverride = -1; }
            copy.Stop();
        }

        // A camera on the owner's -Z side at distance metres; the vertical field of view covers ±2.2 m at the owner.
        static Camera MakeCamera(string name, float distance)
        {
            var camera = new GameObject(name).AddComponent<Camera>();
            camera.fieldOfView = 2 * Mathf.Atan(2.2f / distance) * Mathf.Rad2Deg;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.aspect = (float)Width / Height;
            camera.transform.position = new Vector3(0, 0, -distance);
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

        static (int red, int green, int blue) Count(Texture2D image)
        {
            int red = 0, green = 0, blue = 0;
            foreach (var pixel in image.GetPixels())
            {
                bool High(float value) => value > 0.5f;
                bool Low(float value) => value < 0.25f;
                if (High(pixel.r) && Low(pixel.g) && Low(pixel.b)) red++;
                else if (Low(pixel.r) && High(pixel.g) && Low(pixel.b)) green++;
                else if (Low(pixel.r) && Low(pixel.g) && High(pixel.b)) blue++;
            }
            return (red, green, blue);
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
