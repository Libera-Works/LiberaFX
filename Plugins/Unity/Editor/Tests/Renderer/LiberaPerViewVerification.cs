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
    /// #285 per-camera evaluation (docs/design/camera-views.md "Per-view evaluation"). Fixtures: CommentImageSmokeTests
    /// --draw-order-fixtures DIR (DrawOrderTests.PerView.cs); LIBERAFX_DRAW_ORDER_FIXTURES=DIR. per-view.lfxp (a CPU sprite
    /// on the GPU sprite chain), per-view-gpu.lfxp (GPU sprites), per-view-gpu-ribbon.lfxp (GPU ribbons), per-view-ribbon.lfxp
    /// and per-view-chain-ribbon.lfxp (CPU ribbons: a list and a particle topology) colour their cards by the camera: red when the Render View's position X is at least 0, green below. Two Game cameras on either
    /// side look at the owner in one scene (as in split screen): each sees only its own colour, not one pixel of the
    /// other's, in every frame. One camera alone sees one colour. per-view-model.lfxp (a CPU model),
    /// per-view-gpu-model.lfxp (GPU models) and per-view-metaball.lfxp (a CPU surface) scale what they draw by the camera: the camera at X of at least 0 sees it, the
    /// other one sees nothing. per-view-wrap.lfxp (a CPU sprite) and per-view-wrap-gpu.lfxp (GPU sprites): the same with Camera
    /// Wrap, which brings the sprite to the owner for the one camera only. per-view-decal.lfxp (a CPU decal) and per-view-gpu-decal.lfxp (GPU decals) size their boxes by the
    /// camera: a decal is one object for every camera, so it follows the main camera (the warning about it needs real
    /// frames: LiberaDecalCameraVerification). LIBERAFX_PER_VIEW_ARTIFACTS keeps the captures. Exits the
    /// Editor (0 = pass).
    /// </summary>
    public static class LiberaPerViewVerification
    {
        const int Width = 160, Height = 120, MinimumPixels = 20;
        static readonly List<string> failures = new List<string>();
        static long particlesRead; // by the last advance of Look

        public static void Run()
        {
            Exception failure = null;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("Per-view FAILED: " + failure);
            else Debug.Log("PASS: Unity evaluates camera-dependent cards per camera");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            LiberaFxLodViews.Reset();
            var left = MakeCamera("Left Camera", -3);
            var right = MakeCamera("Right Camera", 3);
            CheckNumbers(left, right, Path.Combine(directory, "per-view.lfxp"));
            foreach (var file in new[] { "per-view.lfxp", "per-view-gpu.lfxp", "per-view-gpu-ribbon.lfxp", "per-view-ribbon.lfxp",
                         "per-view-chain-ribbon.lfxp" })
                Check(directory, file, left, right);
            foreach (var file in new[] { "per-view-model.lfxp", "per-view-gpu-model.lfxp", "per-view-gpu-shape.lfxp",
                         "per-view-metaball.lfxp", // the shape: LIBERA FX's own box with an engine material (#380)
                         "per-view-wrap.lfxp", "per-view-wrap-gpu.lfxp" })
                CheckModel(directory, file, left, right);
            CheckDecals(directory, left, right);
        }

        // #388: which camera draws which view goes by the numbers of the names. The lists are made again after a change, not for an effect that
        // starts or ends, and a question allocates nothing.
        static void CheckNumbers(Camera left, Camera right, string file)
        {
            var game = LiberaFxSharedNameList.Name("Game");
            var map = LiberaFxSharedNameList.Name("PerViewMap");
            var lower = LiberaFxSharedNameList.Name("perviewmap");
            void Is(string when, bool leftGame, bool leftMap, bool rightGame, bool rightMap)
            {
                var found = (LiberaFxRenderViewFilter.Draws(left, game), LiberaFxRenderViewFilter.Draws(left, map),
                    LiberaFxRenderViewFilter.Draws(right, game), LiberaFxRenderViewFilter.Draws(right, map));
                Check(found == (leftGame, leftMap, rightGame, rightMap), "Render Views, " + when + ": " + found);
                Check(!LiberaFxRenderViewFilter.Draws(left, lower), "Render Views, " + when + ": a name in lower case is another name.");
            }
            Is("no list", true, false, true, false);
            var tag = left.gameObject.AddComponent<LiberaFxRenderViews>();
            var other = new GameObject("Render View numbers").AddComponent<LiberaFxEffect>();
            try
            {
                Is("an empty list", true, false, true, false);
                tag.Views = new[] { "not a name!" };
                Is("only a name that cannot be", true, false, true, false);
                tag.Views = new[] { "PerViewMap" };
                Is("a list", false, true, true, false);
                Check(LiberaFxRenderViewFilter.CameraFor(map, right) == left && LiberaFxRenderViewFilter.CameraFor(game, right) == right,
                    "Render Views: a view is evaluated for the camera that draws it.");
                tag.Views[0] = "Game"; // a copy
                Is("a changed copy", false, true, true, false);
                tag.Views = new[] { "PerViewMap", "Game" };
                Is("a list with Game", true, true, true, false);
                tag.enabled = false;
                Is("the list is off", true, false, true, false);
                tag.enabled = true;

                other.SetCameraView("PerViewMap", right);
                Is("an effect maps the other camera", true, true, false, true);
                var builds = LiberaFxRenderViewFilter.BuildsForTest;
                other.SetCameraView("PerViewMap", right);
                var played = Play("per-view.lfxp", File.ReadAllBytes(file), null);
                Is("an effect starts", true, true, false, true);
                played.Stop();
                Object.DestroyImmediate(played.gameObject);
                Is("an effect ends", true, true, false, true);
                Check(LiberaFxRenderViewFilter.BuildsForTest == builds, "Render Views: an effect that starts and ends makes no lists again.");
                var allocated = LiberaManagedAllocations.Count(() =>
                {
                    for (var index = 0; index < 20; ++index)
                    {
                        LiberaFxRenderViewFilter.Draws(left, map);
                        LiberaFxRenderViewFilter.Draws(right, game);
                        LiberaFxRenderViewFilter.CameraFor(map, right);
                    }
                });
                Check(allocated == 0, "Render Views: the questions of a frame allocate " + allocated + " objects.");
                other.SetCameraView("PerViewMap", null);
                Is("the mapping is gone", true, true, true, false);
                other.SetCameraView("PerViewMap", right);
                other.gameObject.SetActive(false);
                other.ReleaseInEditMode(); // Unity calls no OnDisable of it outside Play
                Is("the mapping effect is off", true, true, true, false);
            }
            finally
            {
                Object.DestroyImmediate(tag);
                Object.DestroyImmediate(other.gameObject);
            }
            Is("the list is gone", true, false, true, false);
        }

        // The projectors placed while the main camera is on one side, on the other, and back.
        static void CheckDecals(string directory, Camera left, Camera right)
        {
            if (!LiberaFxDecalProjectors.Available)
            {
                Debug.Log("OBS: per view decals: not checked, this project has no URP DecalProjector.");
                return;
            }
            var tag = left.tag;
            var place = left.transform.position;
            left.tag = "MainCamera";
            try
            {
                foreach (var file in new[] { "per-view-decal.lfxp", "per-view-gpu-decal.lfxp" })
                {
                    var bytes = File.ReadAllBytes(Path.Combine(directory, file));
                    right.enabled = false;
                    var component = Play(file, bytes, null);
                    var time = 3 / 60d;
                    var shown = new int[4];
                    for (var turn = 0; turn < shown.Length; ++turn)
                    {
                        // One camera, then two; then the main camera on the other side, and back.
                        if (turn == 1) right.enabled = true;
                        left.transform.position = turn == 2 ? new Vector3(-place.x, place.y, place.z) : place;
                        for (var frame = 0; frame < 6; ++frame)
                        {
                            Require(component.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + component.LastError);
                            Object.DestroyImmediate(Capture(left));
                            if (right.enabled) Object.DestroyImmediate(Capture(right));
                            foreach (var gpu in component.GpuParticles()) gpu.FlushDecalsForVerification();
                        }
                        foreach (var item in component.GetComponentsInChildren<Transform>())
                            if (item.name.StartsWith("Libera FX decal", StringComparison.Ordinal)) ++shown[turn];
                    }
                    Debug.Log($"OBS: per view {file}: decals {string.Join(", ", shown)}");
                    Check(shown[0] > 0 != shown[2] > 0 && shown[1] == shown[0] && shown[3] == shown[0],
                        $"{file}: the decals follow the main camera: {string.Join(", ", shown)}.");
                    component.Stop();
                    Object.DestroyImmediate(component.gameObject);
                }
            }
            finally
            {
                left.tag = tag;
                left.transform.position = place;
                right.enabled = true;
            }
        }

        static void Check(string directory, string file, Camera left, Camera right)
        {
            var path = Path.Combine(directory, file);
            Require(File.Exists(path), "Missing fixture " + path);
            var bytes = File.ReadAllBytes(path);
            var component = Play(file, bytes, null);
            var time = 3 / 60d;
            (int red, int green) a = default, b = default;
            for (var frame = 0; frame < 6; ++frame)
            {
                Require(component.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + component.LastError);
                var leftImage = Capture(left);
                var rightImage = Capture(right);
                a = RedGreen(leftImage);
                b = RedGreen(rightImage);
                var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_PER_VIEW_ARTIFACTS");
                if (frame == 5 && !string.IsNullOrEmpty(artifacts))
                {
                    Directory.CreateDirectory(artifacts);
                    File.WriteAllBytes(Path.Combine(artifacts, Path.GetFileNameWithoutExtension(file) + ".left.png"), leftImage.EncodeToPNG());
                    File.WriteAllBytes(Path.Combine(artifacts, Path.GetFileNameWithoutExtension(file) + ".right.png"), rightImage.EncodeToPNG());
                }
                Object.DestroyImmediate(leftImage);
                Object.DestroyImmediate(rightImage);
                // The first frames: the cameras are not known yet (they are noted while they render).
                if (frame < 2) continue;
                var leftIsRed = a.red > a.green;
                var ownLeft = leftIsRed ? a.red : a.green;
                var otherLeft = leftIsRed ? a.green : a.red;
                var ownRight = leftIsRed ? b.green : b.red;
                var otherRight = leftIsRed ? b.red : b.green;
                Check(ownLeft > MinimumPixels && otherLeft == 0 && ownRight > MinimumPixels && otherRight == 0,
                    $"{file} frame {frame}: each camera sees only its own colour (one red, one green): left {a}, right {b}.");
            }
            Debug.Log($"OBS: per view {file}: left {a}, right {b}");
            // One camera alone: one colour.
            right.enabled = false;
            for (var frame = 0; frame < 3; ++frame)
            {
                Require(component.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + component.LastError);
                var leftImage = Capture(left);
                a = RedGreen(leftImage);
                Object.DestroyImmediate(leftImage);
            }
            Debug.Log($"OBS: per view {file} one camera: left {a}");
            Check(a.red + a.green > MinimumPixels && (a.red == 0 || a.green == 0), $"{file}: alone, the left camera sees one colour: {a}.");
            right.enabled = true;
            component.Stop();
            Object.DestroyImmediate(component.gameObject);
        }

        // Models: exactly one camera sees the white cube, and after the cameras changed places the other one does.
        static void CheckModel(string directory, string file, Camera left, Camera right)
        {
            var path = Path.Combine(directory, file);
            Require(File.Exists(path), "Missing fixture " + path);
            var bytes = File.ReadAllBytes(path);
            var shader = Shader.Find("Libera/GPU Model Unlit");
            Require(shader != null && shader.isSupported, "The Libera/GPU Model Unlit shader is unavailable.");
            var material = new Material(shader);
            var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = primitive.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(primitive);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube",
                    mesh = mesh, defaultMaterials = new[] { material } } });
            if (file.Contains("shape"))
                typeof(LiberaFxUnityBindingAsset).GetField("materials", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "builtin:unlit-color", material = material,
                        parameterMappings = new[] { new LiberaFxUnityMaterialPropertyBinding { authoredName = "Color", unityPropertyName = "_Color" } } } });
            var component = Play(file, bytes, bindings);
            var time = 3 / 60d;
            var first = Look(component, left, right, ref time, 6);
            // #303: the one particle of a CPU card is read once for both cameras' copies.
            Check(file.Contains("gpu") ? particlesRead == 0 : particlesRead == 1, $"{file}: two cameras read the one particle once, not {particlesRead} times.");
            var position = left.transform.position;
            var rotation = left.transform.rotation;
            left.transform.SetPositionAndRotation(right.transform.position, right.transform.rotation);
            right.transform.SetPositionAndRotation(position, rotation);
            var swapped = Look(component, left, right, ref time, 4);
            right.transform.SetPositionAndRotation(left.transform.position, left.transform.rotation);
            left.transform.SetPositionAndRotation(position, rotation);
            Debug.Log($"OBS: per view {file}: left {first.left}, right {first.right}; swapped left {swapped.left}, right {swapped.right}");
            Check(first.left > MinimumPixels && first.right == 0 || first.right > MinimumPixels && first.left == 0,
                $"{file}: one camera sees the model and the other none of it: {first}.");
            Check(first.left > 0 ? swapped.right > MinimumPixels && swapped.left == 0 : swapped.left > MinimumPixels && swapped.right == 0,
                $"{file}: after the cameras changed places the other one sees it: {first} then {swapped}.");
            component.Stop();
            Object.DestroyImmediate(component.gameObject);
            Object.DestroyImmediate(material);
        }

        // The pixels that are not background after some frames in which both cameras render.
        static (int left, int right) Look(LiberaFxEffect component, Camera left, Camera right, ref double time, int frames)
        {
            (int left, int right) seen = default;
            for (var frame = 0; frame < frames; ++frame)
            {
                var reads = LiberaFxCpuParticleRenderInstance.ParticleReads;
                Require(component.AdvancePreview(time += 1 / 60d) == NativeResult.Ok, "Advance failed: " + component.LastError);
                particlesRead = LiberaFxCpuParticleRenderInstance.ParticleReads - reads;
                var leftImage = Capture(left);
                var rightImage = Capture(right);
                seen = (Drawn(leftImage), Drawn(rightImage));
                Object.DestroyImmediate(leftImage);
                Object.DestroyImmediate(rightImage);
            }
            return seen;
        }

        static int Drawn(Texture2D image)
        {
            var drawn = 0;
            foreach (var pixel in image.GetPixels())
                if (Mathf.Max(pixel.r, pixel.g, pixel.b) > 0.1f) drawn++;
            return drawn;
        }

        // A camera at (x, 0, -6) looking at the owner.
        static Camera MakeCamera(string name, float x)
        {
            var camera = new GameObject(name).AddComponent<Camera>();
            camera.fieldOfView = 30;
            camera.nearClipPlane = 0.1f;
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.aspect = (float)Width / Height;
            camera.transform.position = new Vector3(x, 0, -6);
            camera.transform.LookAt(Vector3.zero);
            return camera;
        }

        static LiberaFxEffect Play(string name, byte[] package, LiberaFxUnityBindingAsset bindings)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(package);
            var gameObject = new GameObject(name);
            gameObject.SetActive(false);
            var component = gameObject.AddComponent<LiberaFxEffect>();
            Require(component.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, name + ": configuration failed: " + component.LastError);
            gameObject.SetActive(true);
            Require(component.Play() == NativeResult.Ok, name + " does not play: " + component.LastError);
            for (var frame = 1; frame <= 3; ++frame)
                Require(component.AdvancePreview(frame / 60d) == NativeResult.Ok, name + ": advance failed: " + component.LastError);
            return component;
        }

        static (int red, int green) RedGreen(Texture2D image)
        {
            int red = 0, green = 0;
            foreach (var pixel in image.GetPixels())
            {
                if (pixel.r > 0.5f && pixel.g < 0.25f && pixel.b < 0.25f) red++;
                else if (pixel.g > 0.5f && pixel.r < 0.25f && pixel.b < 0.25f) green++;
            }
            return (red, green);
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
