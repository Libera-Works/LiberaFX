using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #332: the models of CPU particles of several effects share one draw, as Unreal's Libera.Runtime.ModelBatching. Eight fountains
    /// of turned, stretched cubes with turned and scaled owners overlap in the picture, one of them stopped. With the time stopped the picture
    /// with shared draws equals the picture of each effect drawn alone, and the draws are counted: one for each material, none
    /// shared for blended cubes sorted by depth. Two cameras, where the sort needs a copy for each, give two batches. Fixtures:
    /// LIBERAFX_MODEL_BATCHING_FIXTURES = the regen-fixtures.py root. Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaModelBatchingVerification
    {
        const string Key = "LiberaModelBatchingVerification.Active";
        const int Effects = 8, Stopped = 5, Settle = 45;

        sealed class Case
        {
            internal string name, file;
            internal int batches, materials; // materials 0: the package's own
            internal bool blended, secondCamera;
        }

        static readonly Case[] cases =
        {
            new Case { name = "one material", file = "-engine", batches = 1, materials = 1 },
            new Case { name = "two materials", file = "-engine", batches = 2, materials = 2 },
            new Case { name = "translucent", file = "-engine", batches = 1, materials = 1, blended = true },
            new Case { name = "opaque", file = "-opaque", batches = 1 },
            new Case { name = "opaque sorted", file = "-opaque-sorted", batches = 1, secondCamera = true },
            new Case { name = "alpha", file = "", batches = 1 },
            new Case { name = "alpha sorted", file = "-sorted", batches = 0 }
        };

        // The particle's colour reaches the material in the last free UV channel.
        const string ShaderText = @"Shader ""Hidden/LiberaFxCheck/Model batching"" {
Properties { _Color(""Color"", Color) = (1, 1, 1, 1) _Source("""", Float) = 1 _Target("""", Float) = 0 _Write("""", Float) = 1 }
SubShader { Pass { Blend [_Source] [_Target] ZWrite [_Write]
CGPROGRAM
#pragma vertex vert
#pragma fragment frag
#include ""UnityCG.cginc""
float4 _Color;
struct v2f { float4 position : SV_POSITION; float4 color : TEXCOORD0; };
v2f vert(float4 vertex : POSITION, float3 normal : NORMAL, float4 custom : TEXCOORD7)
{
    v2f o;
    o.position = UnityObjectToClipPos(vertex);
    o.color = float4((custom.rgb * 0.5 + 0.25) * (0.6 + 0.4 * normal) * _Color.rgb, 0.4);
    return o;
}
float4 frag(v2f i) : SV_Target { return i.color; }
ENDCG } } }";

        static readonly List<string> failures = new List<string>();
        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static readonly Material[] materials = new Material[2];
        static Mesh cube;
        static Camera camera, second;
        static RenderTexture target;
        static Color32[] shared;
        static int current, frame;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "model-batching-verification.txt");

        static LiberaModelBatchingVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Require(SystemInfo.supportsComputeShaders, "A compute-capable graphics device is required.");
                Time.captureFramerate = 60;
                target = new RenderTexture(384, 384, 24, RenderTextureFormat.ARGB32);
                camera = MakeCamera("Model batching camera", new Vector3(0, 2, 8));
                camera.tag = "MainCamera";
                var primitive = GameObject.CreatePrimitive(PrimitiveType.Cube);
                cube = primitive.GetComponent<MeshFilter>().sharedMesh;
                Object.Destroy(primitive);
                var shader = ShaderUtil.CreateShaderAsset(ShaderText);
                Require(shader && shader.isSupported, "The test shader does not compile.");
                for (var index = 0; index < 2; ++index) materials[index] = new Material(shader);
                Start();
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        static Camera MakeCamera(string name, Vector3 eye)
        {
            var made = new GameObject(name).AddComponent<Camera>();
            made.transform.position = eye;
            made.transform.LookAt(new Vector3(0, 0.5f, 0));
            made.clearFlags = CameraClearFlags.SolidColor;
            made.backgroundColor = Color.black;
            made.targetTexture = target;
            return made;
        }

        static void Start()
        {
            var item = cases[current];
            var root = Environment.GetEnvironmentVariable("LIBERAFX_MODEL_BATCHING_FIXTURES");
            Require(Path.IsPathRooted(root ?? "") && Directory.Exists(root), "Set LIBERAFX_MODEL_BATCHING_FIXTURES.");
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(root, "comparison", "engine-fountain-cubes" + item.file + ".lfxp")));
            foreach (var material in materials)
            {
                material.renderQueue = item.blended ? 3000 : 2000;
                material.SetFloat("_Source", (float)(item.blended ? UnityEngine.Rendering.BlendMode.SrcAlpha : UnityEngine.Rendering.BlendMode.One));
                material.SetFloat("_Target", (float)(item.blended ? UnityEngine.Rendering.BlendMode.OneMinusSrcAlpha : UnityEngine.Rendering.BlendMode.Zero));
                material.SetFloat("_Write", item.blended ? 0 : 1);
            }
            for (var index = 0; index < Effects; ++index)
            {
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Bind(bindings, "renderAssets", new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube", mesh = cube } });
                if (item.materials != 0)
                    Bind(bindings, "materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "builtin:unlit-color", material = materials[index % item.materials],
                        parameterMappings = new[] { new LiberaFxUnityMaterialPropertyBinding { authoredName = "Color", unityPropertyName = "_Color" } } } });
                // Two rows; neighbours overlap in the picture.
                var back = index >= 4;
                var owner = new GameObject("Model batching " + index);
                owner.transform.SetPositionAndRotation(new Vector3((index % 4 - 1.5f) * 0.9f + (back ? 0.3f : 0), back ? 0.4f : -0.2f, back ? -1.7f : 0),
                    Quaternion.Euler(15 * index, 35 * index, 0));
                owner.transform.localScale = Vector3.one * (0.6f + 0.1f * index);
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, item.name + ": configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, item.name + ": play: " + effect.LastError);
                effects.Add(effect);
            }
            LiberaFxCpuSpriteBatches.Enabled = true;
            Time.timeScale = 1;
            frame = 0;
        }

        static void Bind(LiberaFxUnityBindingAsset bindings, string field, object value) =>
            typeof(LiberaFxUnityBindingAsset).GetField(field, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings, value);

        static void Step()
        {
            try
            {
                var item = cases[current];
                switch (++frame)
                {
                    case Settle - 5:
                        effects[Stopped].Stop();
                        break;
                    case Settle:
                        Time.timeScale = 0; // the next frames draw the same particles
                        break;
                    case Settle + 3:
                        Count(item, "shared", item.batches, item.batches == 0 ? 0 : Effects - 1);
                        shared = Capture(item.name + ", shared", item.batches == 0 ? Effects - 1 : item.batches);
                        LiberaFxCpuSpriteBatches.Enabled = false;
                        break;
                    case Settle + 6:
                        Count(item, "alone", 0, 0);
                        Compare(item.name, Capture(item.name + ", alone", Effects - 1));
                        LiberaFxCpuSpriteBatches.Enabled = true;
                        if (item.secondCamera) second = MakeCamera("Model batching second camera", new Vector3(7, 3, -5));
                        else frame = Settle + 19;
                        break;
                    case Settle + 19:
                        Count(item, "two cameras", 2 * item.batches, 2 * item.batches * (Effects - 1));
                        Compare(item.name + ", two cameras", Capture(item.name + ", two cameras", item.batches));
                        break;
                    case Settle + 20:
                        if (second) Object.Destroy(second.gameObject);
                        second = null;
                        foreach (var effect in effects) Object.Destroy(effect.gameObject);
                        effects.Clear();
                        break;
                    case Settle + 23:
                        Count(item, "without effects", 0, 0);
                        if (++current == cases.Length) Finish(null);
                        else Start();
                        break;
                }
            }
            catch (Exception error) { Finish(error); }
        }

        static void Count(Case item, string when, int wantedBatches, int wantedMembers)
        {
            LiberaFxCpuSpriteBatches.Counts(out var batches, out var members);
            Check(batches == wantedBatches && members == wantedMembers, item.name + ", " + when + ": " + batches + " batches with " + members +
                " draws, wanted " + wantedBatches + " with " + wantedMembers);
        }

        // The picture of the first camera, which has to take so many draws of the cubes.
        static Color32[] Capture(string what, int wantedDraws)
        {
            var draws = new HashSet<LiberaFxRenderSubmission>();
            var before = LiberaFxRenderSubmission.Issued;
            LiberaFxRenderSubmission.Issued = (submission, view, bounds, queue) =>
            {
                if (view == camera && submission.expandedFrom == cube) draws.Add(submission);
            };
            try { camera.Render(); }
            finally { LiberaFxRenderSubmission.Issued = before; }
            Check(draws.Count == wantedDraws, what + ": " + draws.Count + " draws, wanted " + wantedDraws);
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(target.width, target.height, TextureFormat.RGBA32, false);
            image.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
            image.Apply();
            RenderTexture.active = previous;
            var pixels = image.GetPixels32();
            Object.Destroy(image);
            return pixels;
        }

        // As in Unreal: a batch adds the owner's place in another order, so a few pixels at edges may differ.
        static void Compare(string what, Color32[] alone)
        {
            int drawn = 0, different = 0, worst = 0;
            for (var index = 0; index < alone.Length; ++index)
            {
                Color32 a = shared[index], b = alone[index];
                if (b.r + b.g + b.b > 12) ++drawn;
                var wrong = Math.Max(Math.Abs(a.r - b.r), Math.Max(Math.Abs(a.g - b.g), Math.Abs(a.b - b.b)));
                worst = Math.Max(worst, wrong);
                if (wrong > 1) ++different;
            }
            report += what + ": drawn=" + drawn + " different=" + different + " worst=" + worst + "\n";
            Check(drawn > 200, what + ": the cubes are drawn (" + drawn + " pixels)");
            Check(different * 200 <= drawn, what + ": " + different + " of " + drawn + " drawn pixels differ, worst " + worst);
        }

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
            Time.timeScale = 1;
            LiberaFxCpuSpriteBatches.Enabled = true;
            foreach (var effect in effects.Where(effect => effect)) Object.Destroy(effect.gameObject);
            if (error == null && failures.Count > 0)
                error = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            File.WriteAllText(ResultPath, (error == null ? "PASS\n" : "FAIL\n" + error + "\n") + report);
            if (error != null) Debug.LogError("Model batching FAILED: " + error + "\n" + report);
            else Debug.Log("PASS: model batching\n" + report);
            LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
