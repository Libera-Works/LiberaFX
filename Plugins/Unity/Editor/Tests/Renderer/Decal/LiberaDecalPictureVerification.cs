using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #438: the picture of a decal lies the same way as in Unreal and Godot (Libera.Runtime.DecalPicture, decal_box_smoke): its
    /// right side is the box's +X and its top the box's +Z. The picture has a colour in each quarter: red and green above, blue
    /// and white below. decal-box.lfxp: the Direct Decal of 6 x 1 x 3 m at x = 4, turned 30 degrees. decal-picture-gpu.lfxp:
    /// one GPU decal of the same size at the origin, not turned. Points outside the box are black.
    /// Then the playing effect moves to a layer that the camera does not draw: its decal goes with it, and comes back with it.
    /// Fixtures: LiberaFx.Tests --visual-check-fixtures DIR; set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES=DIR. Needs URP.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaDecalPictureVerification
    {
        const string Key = "LiberaDecalPictureVerification.Active";
        const int Width = 1024, Height = 512;
        static LiberaFxEffect effect;
        static Camera camera;
        static Material material;
        static RenderPipelineAsset previousPipeline;
        static int startFrame, index, layer; // layer: what the effect lies on, 8: one that the camera does not draw
        static bool moved; // it was on layer 8 already
        static double startTime;
        static string directory, report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "decal-picture-verification.txt");

        static LiberaDecalPictureVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            try { LiberaVisualScene.CreateUrp(out var note); SessionState.SetString(Key + ".Urp", note); }
            catch (Exception error) { SessionState.SetString(Key + ".Urp", error.GetBaseException().ToString()); }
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
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES.");
                var urp = LiberaVisualScene.SavedUrp();
                Require(urp != null, "URP with a Decal renderer feature: " + SessionState.GetString(Key + ".Urp", ""));
                LiberaVisualScene.UsePipeline(urp);
                LiberaVisualScene.GroundAndSun();
                var shader = Shader.Find("Shader Graphs/Decal");
                Require(shader, "URP's decal shader is in the project.");
                const int side = 64;
                var picture = new Texture2D(side, side, TextureFormat.RGBA32, false) { filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp };
                for (var y = 0; y < side; ++y) // SetPixel counts rows from the bottom
                    for (var x = 0; x < side; ++x)
                        picture.SetPixel(x, y, y >= side / 2 ? x < side / 2 ? Color.red : Color.green : x < side / 2 ? Color.blue : Color.white);
                picture.Apply();
                material = new Material(shader) { name = "Decal picture" };
                material.SetTexture("Base_Map", picture);
                camera = new GameObject("Decal picture camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.orthographic = true;
                camera.orthographicSize = 2.5f;
                camera.cullingMask = ~(1 << 8);
                index = 0;
                Play();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static float MiddleX => index == 0 ? 4 : 0;

        static void Play()
        {
            var file = index == 0 ? "decal-box.lfxp" : "decal-picture-gpu.lfxp";
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var serialized = new SerializedObject(bindings);
            var materials = serialized.FindProperty("materials");
            materials.arraySize = 1;
            materials.GetArrayElementAtIndex(0).FindPropertyRelative("assetIdentity").stringValue = "/Game/LiberaTests/DecalBox.DecalBox";
            materials.GetArrayElementAtIndex(0).FindPropertyRelative("material").objectReferenceValue = material;
            serialized.ApplyModifiedPropertiesWithoutUndo();
            var bytes = File.ReadAllBytes(Path.Combine(directory, file));
            bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(file);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
            owner.SetActive(true);
            camera.transform.SetPositionAndRotation(new Vector3(MiddleX, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
            Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
            layer = 0;
            moved = false;
            startFrame = Time.frameCount;
            startTime = EditorApplication.timeSinceStartup;
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount - startFrame < 10) return;
                if (index == 1)
                {
                    var gpu = effect.GpuParticles().Single();
                    if (gpu.ActiveDecals == 0) // the row is read back some frames late
                    {
                        Require(EditorApplication.timeSinceStartup - startTime < 60, "The GPU decal's row is read back within 60 s.");
                        return;
                    }
                    Require(gpu.ActiveDecals == 1, $"The GPU picture is one decal, not {gpu.ActiveDecals}.");
                }
                var name = (index == 0 ? "decal-picture-direct" : "decal-picture-gpu") + (layer != 0 ? "-other-layer" : moved ? "-back" : "");
                var image = LiberaVisualScene.Capture(camera, Width, Height, name);
                var corners = Letters(image, (.06f, .92f), (.94f, .92f), (.06f, .08f), (.94f, .08f));
                var middles = Letters(image, (.4f, .6f), (.6f, .6f), (.4f, .4f), (.6f, .4f));
                var outside = Letters(image, (-.05f, .5f), (1.05f, .5f), (.5f, -.1f), (.5f, 1.1f));
                report += $"{name}: corners {corners}, near the middle {middles}, outside {outside}\n";
                if (layer != 0)
                {
                    Require(corners == "----" && middles == "----", "A playing effect takes its decal to its new layer, which this camera does not draw: " + report);
                    Move(0);
                    return;
                }
                Require(corners == "RGBW" && middles == "RGBW", "Red and green above, blue and white below: " + report);
                Require(outside == "----", "Nothing outside the 6 x 3 m box: " + report);
                if (!moved)
                {
                    moved = true;
                    Move(8);
                    return;
                }
                Require(effect.Stop() == NativeResult.Ok, "Stop: " + effect.LastError);
                UnityEngine.Object.Destroy(effect.gameObject);
                if (++index < 2) { Play(); return; }
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, report + "PASS: a decal's picture has its right side at the box's +X and its top at +Z\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Move(int to)
        {
            effect.gameObject.layer = layer = to;
            startFrame = Time.frameCount;
        }

        // u to the right and v up in the picture, 0 to 1, as the box lies on the ground.
        static string Letters(Texture2D image, params (float u, float v)[] points)
        {
            var turn = (index == 0 ? 30 : 0) * Mathf.Deg2Rad;
            return string.Concat(points.Select(point =>
            {
                float x = (point.u - .5f) * 6, z = (point.v - .5f) * 3;
                const float scale = Height / 5f; // the camera above the box shows 10 x 5 m, +Z up; GetPixel counts rows from the bottom
                var c = image.GetPixel(Mathf.RoundToInt(Width / 2f + (x * Mathf.Cos(turn) - z * Mathf.Sin(turn)) * scale),
                    Mathf.RoundToInt(Height / 2f + (x * Mathf.Sin(turn) + z * Mathf.Cos(turn)) * scale));
                bool r = c.r > .5f, g = c.g > .5f, b = c.b > .5f;
                return r && g && b ? "W" : r && !g && !b ? "R" : g && !r && !b ? "G" : b && !r && !g ? "B" : Mathf.Max(c.r, c.g, c.b) < .15f ? "-" : "?";
            }));
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            if (error != null)
            {
                Debug.LogException(error);
                File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            }
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
