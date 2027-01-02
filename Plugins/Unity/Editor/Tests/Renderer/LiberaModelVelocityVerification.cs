using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #573 (docs/design/model-velocity.md) the motion vectors of models in URP, in play mode, read from URP's own texture. The boxes of the
    /// surface-{cpu,gpu}-model packages rise with 1 m/s, one is born and one dies every second. A cube of Unity rises beside them as fast: every
    /// pixel of the models must have its vector, with a still and a moving camera, none once the time stops, and none in the frame in which the
    /// game says that it put them elsewhere. Opaque and masked Procedural Materials and a material of URP; CPU models on the GPU chain and on the
    /// CPU path. Translucent ones have no memory for it, and nobody has while no camera asks. Fixtures: LIBERAFX_MATERIAL_PARAMETER_FIXTURES.
    /// Run without -quit; it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaModelVelocityVerification
    {
        const string Key = "LiberaModelVelocityVerification.Active";
        const string Urp = "UnityEngine.Rendering.Universal.{0}, Unity.RenderPipelines.Universal.Runtime";
        const int Size = 512, Warm = 390; // six and a half seconds, so that births and deaths have moved the particles in their arrays
        const float Pitch = 2, Step = 1f / 60;
        static readonly string[] Packages = { "cpu-model-opaque", "cpu-model-masked", "cpu-model", "gpu-model-masked", "gpu-model", "cpu-model-alpha", "gpu-model-alpha" };
        const int Solid = 5, Columns = 8; // the last column is the cube
        static readonly List<string> failures = new List<string>();
        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static ScriptableObject show; // the renderer feature that asks for the motion vectors, and shows them
        static Camera camera;
        static Transform cube;
        static RenderTexture target;
        static int frame, last;
        static long draws;

        static LiberaModelVelocityVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var urp = LiberaVisualScene.SavedUrp();
                urp.GetType().GetProperty("supportsHDR").SetValue(urp, true);
                AddFeature(urp);
                LiberaVisualScene.UsePipeline(urp);
                LiberaFxCpuSpriteGpu.Enabled = true;
                Time.captureDeltaTime = Step;
                target = new RenderTexture(Size, Size, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
                camera = new GameObject("Camera") { tag = "MainCamera" }.AddComponent<Camera>();
                camera.gameObject.AddComponent(Find("UniversalAdditionalCameraData")); // without it URP never sets the matrices of its motion vectors
                camera.targetTexture = target;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.orthographic = true;
                camera.orthographicSize = Columns * Pitch / 2;
                camera.transform.position = new Vector3(0, 2, -9);
                var material = new Material(Shader.Find("Universal Render Pipeline/Unlit"));
                for (var index = 0; index < Packages.Length; ++index) effects.Add(Add("surface-" + Packages[index], X(index), material));
                cube = GameObject.CreatePrimitive(PrimitiveType.Cube).transform;
                cube.GetComponent<MeshRenderer>().sharedMaterial = material;
                cube.position = new Vector3(X(Columns - 1), 2 - Step * Warm, 0);
                EditorApplication.update += Next;
            }
            catch (Exception error) { Finish(error); }
        }

        static float X(int column) => (column - (Columns - 1) / 2f) * Pitch;

        // URP's own full screen pass: it asks for motion vectors and depth, so URP makes them, without temporal anti-aliasing and its jitter.
        static void AddFeature(RenderPipelineAsset urp)
        {
            var shader = Shader.Find("Hidden/LiberaFx/Verification/Velocity");
            Require(shader && shader.isSupported, "The test shader of the motion vectors compiles.");
            var type = Find("FullScreenPassRendererFeature");
            show = (ScriptableObject)ScriptableObject.CreateInstance(type);
            show.name = "Motion vectors";
            void Set(string field, object value) => type.GetField(field).SetValue(show, value);
            Set("passMaterial", new Material(shader));
            Set("fetchColorBuffer", false);
            var inputs = Find("ScriptableRenderPassInput");
            Set("requirements", Enum.ToObject(inputs, (int)Enum.Parse(inputs, "Motion") | (int)Enum.Parse(inputs, "Depth")));
            type.GetMethod("SetActive").Invoke(show, new object[] { false });
            var data = ((Array)urp.GetType().GetField("m_RendererDataList", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance).GetValue(urp)).GetValue(0);
            ((IList)Find("ScriptableRendererData").GetProperty("rendererFeatures").GetValue(data)).Add(show);
            Find("ScriptableRendererData").GetMethod("SetDirty", Type.EmptyTypes).Invoke(data, null);
        }

        static void Ask(bool on)
        {
            show.GetType().GetMethod("SetActive").Invoke(show, new object[] { on });
            if (!on) camera.depthTextureMode = DepthTextureMode.None; // URP never takes the flag away
        }

        static Type Find(string name) => Type.GetType(string.Format(Urp, name)) ?? throw new InvalidOperationException(name + " was not found.");

        static LiberaFxEffect Add(string file, float x, Material material)
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_MATERIAL_PARAMETER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_MATERIAL_PARAMETER_FIXTURES.");
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, file + ".lfxp")));
            var owner = new GameObject(file);
            owner.transform.position = new Vector3(x, 0, 0);
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            var bindings = LiberaMaterialParameterVerification.Bindings(file, LiberaMaterialParameterVerification.Cube(false), material);
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + file + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play " + file + ": " + effect.LastError);
            return effect;
        }

        static void Next()
        {
            if (Time.frameCount == last) return;
            last = Time.frameCount;
            try
            {
                // What is done here shows in the next picture, which the next call reads.
                cube.position += Vector3.up * Time.timeScale * Step;
                switch (++frame)
                {
                    case Warm - 8:
                        Check(LiberaModelVelocity.Alive == 0 && LiberaModelVelocity.Draws == 0, "no memory and no draw while no camera asks: " + LiberaModelVelocity.Alive);
                        Ask(true);
                        break;
                    case Warm:
                        var rising = Read("rising");
                        // The cube is the ruler: without a vector of its own nothing here is proven.
                        var risen = .5f + 128 * Step / (Columns * Pitch); // the part of the picture that the cube rises in a frame, as the shader shows it
                        Require(rising[Columns - 1].covered > 400 && Same(rising[Columns - 1].value, new Vector2(.5f, risen), .01f),
                            "Unity's cube has the motion vector of its movement: " + rising[Columns - 1].value.ToString("F4") + " instead of (0.5, " + risen + ")");
                        All(rising, "rising");
                        Check(LiberaModelVelocity.Alive == Solid, "the opaque and masked draws have memory, the translucent ones not: " + LiberaModelVelocity.Alive);
                        break;
                    case > Warm and < Warm + 5:
                        camera.transform.position += Vector3.right * .02f;
                        break;
                    case Warm + 5:
                        var both = Read("the camera moves");
                        Check(Mathf.Abs(both[Columns - 1].value.x - .5f) > .1f, "the camera moves across: " + both[Columns - 1].value);
                        All(both, "the camera moves");
                        Time.timeScale = 0;
                        break;
                    case Warm + 10:
                        var still = Read("at rest");
                        Check(Same(still[Columns - 1].value, new Vector2(.5f, .5f), .01f), "the cube rests: " + still[Columns - 1].value);
                        All(still, "at rest");
                        Time.timeScale = 1;
                        break;
                    case Warm + 15:
                        Put(false);
                        break;
                    case Warm + 16:
                        var aside = Read("moved aside");
                        for (var index = 0; index < Solid; ++index) Check(aside[index].value.x > .6f, Packages[index] + " moves aside: " + aside[index].value);
                        Put(true);
                        break;
                    case Warm + 17: // a little, so that a vector would show; but the game said it
                        var elsewhere = Read("put elsewhere");
                        for (var index = 0; index < Solid; ++index)
                            Check(Same(elsewhere[index].value, new Vector2(.5f, .5f), .01f), Packages[index] + " has not moved when it was put elsewhere: " + elsewhere[index].value);
                        break;
                    case Warm + 18:
                        All(Read("after that"), "after that");
                        LiberaFxCpuSpriteGpu.Enabled = false;
                        break;
                    case Warm + 24:
                        All(Read("CPU path"), "CPU path");
                        Ask(false);
                        break;
                    case Warm + 28:
                        draws = LiberaModelVelocity.Draws;
                        break;
                    case Warm + 70:
                        Check(LiberaModelVelocity.Alive == 0, "the memory goes when no camera asks: " + LiberaModelVelocity.Alive);
                        Check(LiberaModelVelocity.Draws == draws, "no draw when no camera asks: " + (LiberaModelVelocity.Draws - draws));
                        Finish(null);
                        break;
                }
            }
            catch (Exception error) { Finish(error); }
        }

        static void Put(bool told)
        {
            foreach (var effect in effects)
            {
                effect.transform.position += Vector3.right * .04f;
                if (told) effect.ReportOwnerJump(0);
            }
        }

        // For each column how many pixels have something, their median, and how many have another vector than the cube.
        static (int covered, int wrong, Vector2 value)[] Read(string name)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Size, Size, TextureFormat.RGBAFloat, false, true);
            image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            LiberaTestCapture.Save(image, name.Replace(' ', '-'));
            var pixels = image.GetPixels();
            UnityEngine.Object.DestroyImmediate(image);
            var found = Enumerable.Range(0, Columns).Select(_ => new List<Vector2>()).ToArray();
            for (var index = 0; index < pixels.Length; ++index)
                if (pixels[index].b > .5f) found[index % Size * Columns / Size].Add(new Vector2(pixels[index].r, pixels[index].g));
            var result = new (int covered, int wrong, Vector2 value)[Columns];
            for (var column = Columns - 1; column >= 0; --column)
            {
                var values = found[column];
                if (values.Count == 0) continue;
                result[column].covered = values.Count;
                result[column].value = new Vector2(values.Select(value => value.x).OrderBy(value => value).ElementAt(values.Count / 2),
                    values.Select(value => value.y).OrderBy(value => value).ElementAt(values.Count / 2));
                result[column].wrong = values.Count(value => !Same(value, result[Columns - 1].value, .02f));
                Debug.Log($"OBS model velocity, {name}, column {column}: {values.Count} pixels, {result[column].value.ToString("F4")}, {result[column].wrong} not the cube's");
            }
            return result;
        }

        static void All((int covered, int wrong, Vector2 value)[] columns, string when)
        {
            for (var index = 0; index < Solid; ++index)
            {
                Check(columns[index].covered > 1000, Packages[index] + " is drawn, " + when + ": " + columns[index].covered);
                Check(columns[index].wrong * 50 < columns[index].covered, Packages[index] + " has the motion vector of the cube, " + when + ": " + columns[index].value +
                    " against " + columns[Columns - 1].value + ", " + columns[index].wrong + " of " + columns[index].covered + " pixels are wrong");
            }
        }

        static bool Same(Vector2 one, Vector2 other, float limit) => Mathf.Abs(one.x - other.x) <= limit && Mathf.Abs(one.y - other.y) <= limit;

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
            EditorApplication.update -= Next;
            SessionState.SetBool(Key, false);
            LiberaFxCpuSpriteGpu.Enabled = true;
            Time.timeScale = 1;
            LiberaVisualScene.UsePipeline(null);
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (error != null) Debug.LogError("Model velocity FAILED: " + error);
            else Debug.Log("PASS: opaque and masked models have the motion vectors of Unity's own moving mesh");
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
