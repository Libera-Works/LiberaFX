using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Where the plane of a Fluid 2D stands and which way round, by the list place.txt (LIBERAFX_FLUID_FIXTURES;
    /// Tests/Fluid2DPlaceFixtures.cs says what its lines mean). Unreal and Godot check the same list.
    /// </summary>
    public static class LiberaFluid2DPlaceVerification
    {
        const int Size = 256;

        public static void Run() => LiberaVerification.End(Verify());

        /// <summary>The list with the built-in pipeline, then with URP: the shader has a pass for each.</summary>
        internal static int Verify()
        {
            var (before, quality) = (GraphicsSettings.defaultRenderPipeline, QualitySettings.renderPipeline);
            try
            {
                QualitySettings.renderPipeline = null;
                GraphicsSettings.defaultRenderPipeline = null;
                var result = VerifyList("built-in");
                var urp = LiberaVisualScene.CreateUrp(out var note);
                if (urp == null)
                {
                    Debug.LogWarning("LIBERA-SKIP {package:urp} the URP half did not run: " + note);
                    return result;
                }
                GraphicsSettings.defaultRenderPipeline = urp;
                return VerifyList("urp") | result;
            }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = before;
                QualitySettings.renderPipeline = quality;
            }
        }

        static int VerifyList(string pipeline)
        {
            var failures = new List<string>();
            LiberaFxEffect effect = null;
            RenderTexture target = null;
            Texture2D image = null;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_FLUID_FIXTURES");
                Require(Path.IsPathRooted(directory ?? ""), "Set LIBERAFX_FLUID_FIXTURES.");
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                target = new RenderTexture(Size, Size, 24, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear); // a new scene removes what was made before
                image = new Texture2D(Size, Size, TextureFormat.RGBAHalf, false, true);
                var camera = new GameObject("Camera").AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.allowMSAA = false;
                camera.allowHDR = true;
                camera.nearClipPlane = .05f;
                camera.farClipPlane = 100;
                camera.targetTexture = target;
                Light sun = null;
                Color[] pixels = null, before = null;
                Require(Texture2D.blackTexture.GetPixel(0, 0) == Color.clear, "What a material reads instead of a fluid that is off covers nothing: " + Texture2D.blackTexture.GetPixel(0, 0));
                var checks = 0;
                var played = 0;
                void Shoot()
                {
                    Draw(camera, target);
                    RenderTexture.active = target;
                    image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
                    image.Apply();
                    RenderTexture.active = null;
                    (before, pixels) = (pixels, image.GetPixels());
                }
                // As in a game, a frame for each step: all steps of a sample in one frame are one long piece of work for the GPU, and
                // Windows resets a graphics card that does not answer for two seconds. Reading a pixel waits for the GPU.
                void Frame()
                {
                    Draw(camera, target);
                    RenderTexture.active = target;
                    image.ReadPixels(new Rect(0, 0, 1, 1), 0, 0);
                    RenderTexture.active = null;
                }
                foreach (var line in File.ReadAllLines(Path.Combine(directory, "place.txt")))
                {
                    var words = line.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                    if (words.Length == 0) continue;
                    float Number(int index) => float.Parse(words[index], CultureInfo.InvariantCulture);
                    Vector3 Point(int index) => new Vector3(Number(index), Number(index + 1), Number(index + 2)); // Unity's axes are those of the effect
                    Vector2 PixelOf(int index) => (Vector2)camera.WorldToViewportPoint(Point(index)) * Size;
                    Color PixelAt(Vector2 place) => pixels[Mathf.Clamp((int)place.y, 0, Size - 1) * Size + Mathf.Clamp((int)place.x, 0, Size - 1)];
                    float Shown(int index) { var seen = PixelAt(PixelOf(index)); return seen.r + seen.g; }
                    switch (words[0])
                    {
                        case "camera":
                            camera.transform.position = Point(1);
                            camera.transform.LookAt(Point(4));
                            camera.fieldOfView = Number(7);
                            camera.orthographic = false;
                            break;
                        case "orthographic":
                            camera.transform.position = Point(1);
                            camera.transform.LookAt(Point(4));
                            camera.orthographicSize = Number(7) / 2;
                            camera.orthographic = true;
                            break;
                        case "play":
                            if (effect) { effect.Stop(); Object.DestroyImmediate(effect.gameObject); }
                            effect = Play(Path.Combine(directory, words[1]), played = (int)Number(2), Frame);
                            Shoot();
                            break;
                        case "tier":
                            LiberaFxQuality.Tier = (int)Number(1);
                            if (Number(2) == 0) break;
                            for (var end = played + (int)Number(2); played < end;)
                            {
                                Require(effect.AdvancePreview(++played / 60d) == NativeResult.Ok, line + ": " + effect.LastError);
                                Frame();
                            }
                            Shoot();
                            break;
                        case "ambient":
                            var around = new SphericalHarmonicsL2();
                            around.AddAmbientLight(new Color(Number(1), Number(2), Number(3)));
                            RenderSettings.ambientMode = AmbientMode.Custom;
                            RenderSettings.ambientProbe = around;
                            break;
                        case "sun":
                            if (!sun) sun = new GameObject("Sun").AddComponent<Light>();
                            sun.type = LightType.Directional;
                            sun.intensity = Number(4);
                            sun.enabled = Number(4) > 0;
                            sun.transform.rotation = Quaternion.LookRotation(-Point(1));
                            break;
                        case "shows":
                            if (Mathf.Abs(Shown(1) - Number(4)) > Number(4) * .1f) failures.Add($"{line}: light {Shown(1):F3}");
                            checks++;
                            break;
                        case "picture":
                            LiberaTestCapture.Save(image, pipeline == "built-in" ? words[1] : words[1] + "-" + pipeline);
                            break;
                        case "wet":
                        case "dry":
                            var at = PixelOf(1);
                            var colour = PixelAt(at);
                            var light = colour.maxColorComponent;
                            if (words[0] == "wet" ? light <= .1f : light >= .02f) failures.Add($"{line}: pixel {at} has light {light:F3}");
                            checks++;
                            break;
                        case "moved":
                            var sum = Vector2.zero;
                            var weight = 0f;
                            for (var index = 0; index < pixels.Length; index++)
                            {
                                var change = Mathf.Abs(pixels[index].r - before[index].r) + Mathf.Abs(pixels[index].g - before[index].g) + Mathf.Abs(pixels[index].b - before[index].b);
                                if (change < .02f) continue;
                                sum += new Vector2(index % Size, index / Size) * change;
                                weight += change;
                            }
                            for (var other = 4; other + 2 < words.Length; other += 3)
                                if (weight <= 0 || Vector2.Distance(sum / weight, PixelOf(1)) >= Vector2.Distance(sum / weight, PixelOf(other)))
                                    failures.Add($"{line}: the change is around pixel {sum / weight}, not {PixelOf(1)}");
                            checks++;
                            break;
                        case "brighter":
                            var bright = Shown(1);
                            for (var other = 4; other + 2 < words.Length; other += 3)
                                if (bright <= .05f || bright < Shown(other) * 1.2f) failures.Add($"{line}: light {bright:F3}, and {Shown(other):F3} at {other}");
                            checks++;
                            break;
                        case "even":
                            var level = Shown(1);
                            for (var other = 4; other + 2 < words.Length; other += 3)
                                if (level <= .05f || Mathf.Abs(Shown(other) - level) > level * .1f) failures.Add($"{line}: light {level:F3}, and {Shown(other):F3} at {other}");
                            checks++;
                            break;
                        case "dim":
                            if (Shown(1) >= Number(4)) failures.Add($"{line}: light {Shown(1):F3}");
                            checks++;
                            break;
                        default: throw new InvalidDataException("Unknown line in place.txt: " + line);
                    }
                }
                Require(checks > 20, "The list has points.");
                Require(failures.Count == 0, pipeline + ":\n" + string.Join("\n", failures));
                Debug.Log($"PASS: the plane of a Fluid 2D stands where its matrix puts it ({pipeline}, {checks} checks)");
                return 0;
            }
            catch (Exception error)
            {
                Debug.LogException(error);
                return 1;
            }
            finally
            {
                LiberaFxQuality.Tier = -1;
                if (effect) { effect.Stop(); Object.DestroyImmediate(effect.gameObject); }
                RenderTexture.active = null;
                if (target) { target.Release(); Object.DestroyImmediate(target); }
                if (image) Object.DestroyImmediate(image);
            }
        }

        static void Draw(Camera camera, RenderTexture target)
        {
            if (GraphicsSettings.currentRenderPipeline == null) { camera.Render(); return; }
            var request = new RenderPipeline.StandardRequest { destination = target };
            Require(RenderPipeline.SupportsRenderRequest(camera, request), "The pipeline takes a standard render request.");
            RenderPipeline.SubmitRenderRequest(camera, request);
        }

        static LiberaFxEffect Play(string path, int frames, Action drawFrame)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(path));
            var owner = new GameObject(Path.GetFileName(path));
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>(), true) == NativeResult.Ok, path + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, path + ": " + effect.LastError);
            for (var frame = 1; frame <= frames; frame++)
            {
                Require(effect.AdvancePreview(frame / 60d) == NativeResult.Ok, path + ": " + effect.LastError);
                drawFrame();
            }
            return effect;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
