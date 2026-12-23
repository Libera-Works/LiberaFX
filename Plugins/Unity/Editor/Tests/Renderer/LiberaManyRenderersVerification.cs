using System;
using System.IO;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #420 many-renderers.lfxp (--effect-node-fixtures, Tests/ManyRenderersFixture.cs), as Godot's many_renderers_smoke and
    /// Unreal's Libera.Runtime.ManyRenderers: two renderers in one CPU Particle, seen straight from above. At z = 3 two sprites,
    /// red of 2 m at x = -1 and green of 1 m at x = 1.5; at z = -2 the same red sprite and a blue box of 1 m. Every shape is there
    /// in its own colour and size, and Stop leaves nothing. Set LIBERAFX_EFFECT_NODE_FIXTURES; needs URP (LiberaVisualScene).
    /// Exits the Editor (0 = pass).
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaManyRenderersVerification
    {
        const string Key = "LiberaManyRenderersVerification.Active";
        const int Size = 512;
        const float Metres = 10;
        static LiberaFxEffect effect;
        static Camera camera;
        static RenderPipelineAsset previousPipeline;
        static bool stopped;
        static int phaseFrame;

        static LiberaManyRenderersVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            try
            {
                Require(LiberaVisualScene.CreateUrp(out var note) != null, "URP: " + note);
                SessionState.SetBool(Key, true);
                EditorSettings.enterPlayModeOptionsEnabled = false;
                EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
            }
            catch (Exception error)
            {
                Debug.LogError("Many renderers FAILED: " + error);
                EditorApplication.Exit(1);
            }
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureFramerate = 60;
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_EFFECT_NODE_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_EFFECT_NODE_FIXTURES.");
                previousPipeline = GraphicsSettings.defaultRenderPipeline;
                LiberaVisualScene.UsePipeline(LiberaVisualScene.SavedUrp());
                LiberaVisualScene.GroundAndSun();
                camera = new GameObject("Many renderers camera").AddComponent<Camera>();
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.tag = "MainCamera";
                camera.aspect = 1;
                camera.orthographic = true;
                camera.orthographicSize = Metres / 2;
                camera.transform.SetPositionAndRotation(new Vector3(0, 10, 0), Quaternion.LookRotation(Vector3.down, Vector3.forward));
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "many-renderers.lfxp")));
                var owner = new GameObject("Many renderers");
                // Above the ground, so that the ground does not cut the sprites.
                owner.transform.position = new Vector3(0, 1, 0);
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                    "Configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                phaseFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount < phaseFrame + (stopped ? 3 : 10)) return;
                var image = LiberaVisualScene.Capture(camera, Size, Size, stopped ? "many-renderers-stopped" : "many-renderers");
                try
                {
                    foreach (var (z, second) in new[] { (3.0, "green"), (-2.0, "blue") })
                    {
                        Shape(image, -1, z, 2, "red");
                        Shape(image, 1.5, z, 1, second);
                    }
                }
                finally { Object.DestroyImmediate(image); }
                if (stopped)
                {
                    Finish(null);
                    return;
                }
                Require(effect.Stop() == NativeResult.Ok, "Stop: " + effect.LastError);
                stopped = true;
                phaseFrame = Time.frameCount;
            }
            catch (Exception error) { Finish(error); }
        }

        // A square of the given metres at (x, z): its colour inside each edge, black outside; all black after Stop.
        static void Shape(Texture2D image, double x, double z, double metres, string color)
        {
            foreach (var (part, expected) in new[] { (0.0, color), (0.4, color), (0.6, "black") })
                foreach (var (right, forward) in new[] { (1, 0), (-1, 0), (0, 1), (0, -1) })
                {
                    var at = camera.WorldToViewportPoint(World(x + right * part * metres, z + forward * part * metres)) * Size;
                    var pixel = image.GetPixel(Mathf.Clamp((int)at.x, 0, Size - 1), Mathf.Clamp((int)at.y, 0, Size - 1));
                    var wanted = stopped ? "black" : expected;
                    Require(Name(pixel) == wanted, $"The {color} shape of {metres} m at ({x}, {z}), {part} of its size to ({right}, {forward}): " +
                        $"{pixel}, expected {wanted}{(stopped ? " after Stop" : "")}.");
                }
        }

        static string Name(Color color)
        {
            var top = color.maxColorComponent;
            if (top < .1f) return "black";
            if (color.r + color.g + color.b - top > .5f * top) return "mixed";
            return color.r == top ? "red" : color.g == top ? "green" : "blue";
        }

        static Vector3 World(double x, double z)
        {
            Require(effect.ConvertEffectToWorld(SpatialValueKind.Position, new[] { x, 0, z }, out var world) == NativeResult.Ok, "Effect to world: " + effect.LastError);
            return new Vector3((float)world[0], (float)world[1], (float)world[2]);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Check;
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            GraphicsSettings.defaultRenderPipeline = previousPipeline;
            QualitySettings.renderPipeline = null;
            if (error != null) Debug.LogError("Many renderers FAILED: " + error);
            else Debug.Log("PASS: Unity draws every renderer of a system, each in its own colour and size");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
