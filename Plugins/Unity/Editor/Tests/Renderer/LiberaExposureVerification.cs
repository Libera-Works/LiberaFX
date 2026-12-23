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
    /// #284 light that does not depend on the exposure, in play mode with a split screen in URP: two cameras draw in one
    /// frame, one with a Post Exposure of -1 and one with +1 (Color Adjustments in a Volume of its own). The Procedural
    /// Material that ends in Exposure Compensation 0 (exposure-follows.lfxp) follows it; the one with 1 (exposure-free.lfxp)
    /// and an engine material with LiberaParams/Exposure.hlsl have the same colour in both. So do a GPU ribbon, a Fluid 2D and
    /// a Fluid 3D without a material whose Exposure compensation is 1. With post-processing off on one
    /// camera, and in the built-in pipeline, there is no exposure and all of them show their own colour. The effects play on
    /// while the project changes to the built-in pipeline and back. Fixtures: LIBERAFX_DRAW_ORDER_FIXTURES,
    /// LIBERAFX_UNITY_TOPOLOGY_FIXTURES, LIBERAFX_UNITY_FLUID_SAMPLES. Run without -quit; it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaExposureVerification
    {
        const string Key = "LiberaExposureVerification.Active";
        const string Urp = "UnityEngine.Rendering.Universal.{0}, Unity.RenderPipelines.Universal.Runtime";
        const string Core = "UnityEngine.Rendering.{0}, Unity.RenderPipelines.Core.Runtime";
        const int Width = 480, Height = 320;
        const float Red = .2f;
        static readonly string[] Names = { "follows", "free", "engine material" };
        // The draws that have no material of their own, in the lower half of each picture.
        static readonly string[] Plain = { "GPU ribbon", "Fluid 2D", "Fluid 3D" };
        static readonly float[,] light = new float[2, 3];
        static readonly List<string> failures = new List<string>();
        static readonly Camera[] cameras = new Camera[2];
        static readonly Component[] settings = new Component[2];
        static RenderPipelineAsset urp;
        static RenderTexture target;
        static int frame;

        static LiberaExposureVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            if (LiberaVisualScene.CreateUrp(out var note) == null) { Finish(new InvalidOperationException("URP is needed: " + note)); return; }
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                CheckSubGraph();
                urp = LiberaVisualScene.SavedUrp();
                urp.GetType().GetProperty("supportsHDR").SetValue(urp, true);
                LiberaVisualScene.UsePipeline(urp);
                target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
                for (var index = 0; index < 2; ++index) cameras[index] = Look(index);
                Time.captureDeltaTime = 1f / 60f;
                Add("LIBERAFX_DRAW_ORDER_FIXTURES", "exposure-follows", new Vector3(-1.5f, 0, 0), 1);
                Add("LIBERAFX_DRAW_ORDER_FIXTURES", "exposure-free", Vector3.zero, 1);
                Add("LIBERAFX_UNITY_TOPOLOGY_FIXTURES", "gpu-trail-compensated", new Vector3(-1.5f, -3, 0), .25f);
                Add("LIBERAFX_UNITY_FLUID_SAMPLES", "FluidSmoke", new Vector3(0, -3, 0), 1);
                Add("LIBERAFX_UNITY_FLUID_SAMPLES", "Fluid3DSmokeCompensated", new Vector3(1, -3.5f, 0), 1);
                var quad = GameObject.CreatePrimitive(PrimitiveType.Quad);
                quad.transform.position = new Vector3(1.5f, 0, 0);
                var shader = Shader.Find("Hidden/LiberaFx/Verification/Exposure");
                Require(shader && shader.isSupported, "The test shader with Exposure.hlsl compiles.");
                quad.GetComponent<MeshRenderer>().sharedMaterial = new Material(shader);
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        // One half of the picture, with a Volume that only this camera sees.
        static Camera Look(int index)
        {
            var camera = new GameObject("Camera " + index).AddComponent<Camera>();
            camera.targetTexture = target;
            camera.rect = new Rect(index * .5f, 0, .5f, 1);
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.orthographic = true;
            camera.orthographicSize = 3;
            camera.transform.position = new Vector3(0, -1.5f, -5);
            var layer = 4 + index; // Water and UI: any two that exist
            var profile = ScriptableObject.CreateInstance(Find(Core, "VolumeProfile"));
            var adjustments = profile.GetType().GetMethod("Add", new[] { typeof(Type), typeof(bool) })
                .Invoke(profile, new object[] { Find(Urp, "ColorAdjustments"), false });
            var exposure = adjustments.GetType().GetField("postExposure").GetValue(adjustments);
            exposure.GetType().GetProperty("overrideState").SetValue(exposure, true);
            exposure.GetType().GetProperty("value").SetValue(exposure, index == 0 ? -1f : 1f);
            var volume = new GameObject("Volume " + index) { layer = layer }.AddComponent(Find(Core, "Volume"));
            volume.GetType().GetProperty("isGlobal").SetValue(volume, true);
            volume.GetType().GetField("sharedProfile").SetValue(volume, profile);
            settings[index] = camera.gameObject.AddComponent(Find(Urp, "UniversalAdditionalCameraData"));
            settings[index].GetType().GetProperty("volumeLayerMask").SetValue(settings[index], (LayerMask)(1 << layer));
            Post(index, true);
            return camera;
        }

        static void Post(int index, bool on) =>
            settings[index].GetType().GetProperty("renderPostProcessing").SetValue(settings[index], on);

        static Type Find(string where, string name) =>
            Type.GetType(string.Format(where, name)) ?? throw new InvalidOperationException(name + " was not found.");

        static void Add(string folder, string file, Vector3 position, float scale)
        {
            var directory = Environment.GetEnvironmentVariable(folder);
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply " + folder + ".");
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bytes = File.ReadAllBytes(Path.Combine(directory, file + ".lfxp"));
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(file);
            owner.transform.position = position;
            owner.transform.localScale = Vector3.one * scale;
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, LiberaPerViewVerification.GpuBindings(bytes)) == NativeResult.Ok, "Configure " + file + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play " + file + ": " + effect.LastError);
        }

        static void Step()
        {
            try
            {
                switch (++frame)
                {
                    case 66: // the shaders of the first frames may still compile, and the smoke has to rise
                        var red = Capture("split-screen");
                        Near(red[0, 0], Red / 2, "Compensation 0 at -1 stop is half as bright");
                        Near(red[1, 0], Red * 2, "Compensation 0 at +1 stop is twice as bright");
                        for (var draw = 1; draw < 3; ++draw)
                            for (var view = 0; view < 2; ++view)
                                Near(red[view, draw], Red, Names[draw] + ": the same colour in camera " + view);
                        SameLight("two stops apart");
                        Post(1, false);
                        break;
                    case 76:
                        red = Capture("post-processing-off");
                        for (var draw = 0; draw < 3; ++draw)
                            Near(red[1, draw], Red, Names[draw] + ": its own colour without post-processing");
                        Near(red[0, 1], Red, "free: the other camera keeps its own exposure");
                        SameLight("one camera without post-processing");
                        Post(1, true); // the last exposure of URP must not stay behind
                        break;
                    case 80:
                        LiberaVisualScene.UsePipeline(null);
                        break;
                    case 110: // the effects go on playing while the project changes its pipeline: nobody starts them again
                        red = Capture("built-in");
                        for (var draw = 0; draw < 3; ++draw)
                            for (var view = 0; view < 2; ++view)
                                Near(red[view, draw], Red, Names[draw] + ": its own colour in the built-in pipeline, camera " + view);
                        SameLight("the built-in pipeline");
                        LiberaVisualScene.UsePipeline(urp);
                        break;
                    case 140:
                        red = Capture("back-in-urp");
                        Near(red[0, 0], Red / 2, "Compensation 0 follows the exposure again, back in URP, camera 0");
                        Near(red[1, 0], Red * 2, "Compensation 0 follows the exposure again, back in URP, camera 1");
                        for (var draw = 1; draw < 3; ++draw)
                            for (var view = 0; view < 2; ++view)
                                Near(red[view, draw], Red, Names[draw] + ": the same colour again, back in URP, camera " + view);
                        SameLight("back in URP");
                        Finish(null);
                        break;
                }
            }
            catch (Exception error) { Finish(error); }
        }

        // The red in the middle of each draw, per camera, of what the player loop drew this frame.
        static float[,] Capture(string name)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Width, Height, TextureFormat.RGBAFloat, false, true);
            image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            LiberaTestCapture.Save(image, name);
            var red = new float[2, 3];
            for (var view = 0; view < 2; ++view)
                for (var draw = 0; draw < 3; ++draw)
                {
                    var place = cameras[view].WorldToScreenPoint(new Vector3((draw - 1) * 1.5f, 0, 0));
                    red[view, draw] = image.GetPixel((int)place.x, (int)place.y).r;
                    Debug.Log("OBS exposure " + name + ": camera " + view + ", " + Names[draw] + ": red " + red[view, draw]);
                }
            // The lower half: the light of a third of each camera's picture.
            for (var view = 0; view < 2; ++view)
                for (var draw = 0; draw < 3; ++draw)
                {
                    const int Third = Width / 6;
                    var sum = 0f;
                    foreach (var pixel in image.GetPixels(view * Width / 2 + draw * Third, 0, Third, Height / 2))
                        sum += pixel.r + pixel.g + pixel.b;
                    light[view, draw] = sum / (Third * Height / 2);
                    Debug.Log("OBS exposure " + name + ": camera " + view + ", " + Plain[draw] + ": light " + light[view, draw]);
                }
            Object.DestroyImmediate(image);
            return red;
        }

        // Both cameras see the same moment, so a draw with an exposure compensation of 1 gives them the same light.
        // The ribbon's particles are also in the picture, as small sprites that follow the exposure (about a tenth of the
        // light): a wider limit there. Without the compensation the two differ 3.6 times.
        static void SameLight(string when)
        {
            for (var draw = 0; draw < 3; ++draw)
            {
                Check(light[0, draw] > 1e-3f, Plain[draw] + " is in the picture, " + when + ": " + light[0, draw]);
                Check(Mathf.Abs(light[1, draw] - light[0, draw]) <= light[0, draw] * (draw == 0 ? .2f : .06f),
                    Plain[draw] + " without a material: the same light in both cameras, " + when + ": " + light[0, draw] + " and " + light[1, draw]);
            }
        }

        // The Shader Graph helper imports without errors (where Shader Graph is installed).
        static void CheckSubGraph()
        {
            foreach (var guid in AssetDatabase.FindAssets("Exposure"))
            {
                var path = AssetDatabase.GUIDToAssetPath(guid);
                if (!path.EndsWith("LiberaParams/Exposure.shadersubgraph", StringComparison.Ordinal)) continue;
                var graph = AssetDatabase.LoadMainAssetAtPath(path);
                var valid = graph ? graph.GetType().GetField("isValid")?.GetValue(graph) as bool? : null;
                Debug.Log($"OBS: {path}: {(graph ? graph.GetType().Name : "none")}, valid {valid}");
                if (graph && graph.GetType().Name == "SubGraphAsset") Check(valid == true, path + " is a valid sub graph.");
                return;
            }
            Check(false, "LiberaParams/Exposure.shadersubgraph is missing.");
        }

        static void Near(float value, float wanted, string what) =>
            Check(Mathf.Abs(value - wanted) <= wanted * .06f, what + ": " + value + ", expected " + wanted);

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.SetBool(Key, false);
            LiberaVisualScene.UsePipeline(null);
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (error != null) Debug.LogError("Exposure FAILED: " + error);
            else Debug.Log("PASS: light with an exposure compensation of 1 has the same colour in cameras of different exposures");
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
