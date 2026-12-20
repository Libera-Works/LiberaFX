using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using Debug = UnityEngine.Debug;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #344: the lit side of a sprite faces the viewer. CPU (on the GPU chain and on the CPU path), GPU and Direct Draw sprites
    /// whose Engine Material reads the normal stand beside a quad of the engine that faces the camera: with the light on the
    /// camera's side each is as bright as the quad, with the light behind nothing is lit. Same as Godot's lit_sprite_smoke.gd
    /// and Unreal's Libera.Render.LitSprites.
    /// Fixtures: LIBERAFX_MATERIAL_PARAMETER_FIXTURES = the material-parameters folder of regen-fixtures.py.
    /// Run LiberaFx.Unity.Editor.LiberaLitSpriteVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaLitSpriteVerification
    {
        private const string Key = "LiberaLitSpriteVerification.Active";
        private const string Folder = "Assets/LiberaFxLitSpriteCheck";
        private const string ShaderPath = Folder + "/Lit.shader";
        private const float Column = 1.3f;
        private static readonly string[] names = { "the engine's quad", "cpu", "gpu", "direct" };
        private static readonly List<GameObject> effects = new List<GameObject>();
        private static readonly List<string> failures = new List<string>();
        private static Camera camera;
        private static RenderTexture target;
        private static Material material;
        private static string report = "";
        private static int frame;
        private static bool gpuChain;
        private static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "lit-sprite-verification.txt");
        private static string Fixtures => Environment.GetEnvironmentVariable("LIBERAFX_MATERIAL_PARAMETER_FIXTURES");

        static LiberaLitSpriteVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            AssetDatabase.DeleteAsset(Folder);
            Directory.CreateDirectory(Folder);
            var include = AssetDatabase.FindAssets("LiberaSprite").Select(AssetDatabase.GUIDToAssetPath)
                .First(path => path.EndsWith("/Runtime/LiberaSprite.hlsl", StringComparison.Ordinal));
            // Lambert over the mesh's normal; the light's direction is a property, so any pipeline shows the same.
            File.WriteAllText(ShaderPath, @"Shader ""Hidden/LiberaFxCheck/Lit Sprite"" {
Properties { _ToLight(""To the light"", Vector) = (0, 0, -1, 0) }
SubShader { Tags { ""RenderType""=""Opaque"" } Pass { Cull Off CGPROGRAM
#pragma target 4.5
#pragma vertex vert
#pragma fragment frag
#pragma multi_compile_instancing
#pragma instancing_options procedural:LiberaSpriteSetup
#include ""UnityCG.cginc""
#include """ + include + @"""
float4 _ToLight;
struct appdata { float4 vertex : POSITION; float3 normal : NORMAL; UNITY_VERTEX_INPUT_INSTANCE_ID };
struct v2f { float4 position : SV_POSITION; float3 normal : TEXCOORD0; };
v2f vert(appdata v)
{
    UNITY_SETUP_INSTANCE_ID(v);
    v2f o;
    o.position = UnityObjectToClipPos(v.vertex);
    o.normal = UnityObjectToWorldNormal(v.normal);
    return o;
}
float4 frag(v2f i) : SV_Target { return float4((0.5 * saturate(dot(normalize(i.normal), normalize(_ToLight.xyz)))).xxx, 1); }
ENDCG } } }
");
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        private static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Require(Path.IsPathRooted(Fixtures ?? "") && Directory.Exists(Fixtures), "Set LIBERAFX_MATERIAL_PARAMETER_FIXTURES.");
                Time.captureFramerate = 60;
                camera = new GameObject("Lit sprite camera").AddComponent<Camera>();
                camera.tag = "MainCamera";
                camera.transform.position = new Vector3(0, 1, -20);
                camera.orthographic = true;
                camera.orthographicSize = Column * names.Length / 2;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                target = new RenderTexture(256, 256, 24, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
                camera.targetTexture = target;
                camera.aspect = 1;
                var shader = AssetDatabase.LoadAssetAtPath<Shader>(ShaderPath);
                Require(shader && shader.isSupported && !ShaderUtil.ShaderHasError(shader), "the lit shader compiles");
                material = new Material(shader);
                var quad = GameObject.CreatePrimitive(PrimitiveType.Quad);
                quad.transform.position = Place(0);
                quad.GetComponent<Renderer>().sharedMaterial = material;
                Begin(true);
                EditorApplication.update += Step;
            }
            catch (Exception error) { Finish(error); }
        }

        private static Vector3 Place(int column) => new Vector3((column - (names.Length - 1) / 2f) * Column, 0, 0);

        private static void Begin(bool chain)
        {
            foreach (var item in effects) Object.DestroyImmediate(item);
            effects.Clear();
            LiberaFxCpuSpriteGpu.Enabled = gpuChain = chain;
            for (var column = 1; column < names.Length; ++column)
            {
                var bytes = File.ReadAllBytes(Path.Combine(Fixtures, "plain-" + names[column] + "-sprite.lfxp"));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                void Set(string field, object value) =>
                    typeof(LiberaFxUnityBindingAsset).GetField(field, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings, value);
                Set("materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "/Game/LiberaTests/M_Parameters", material = material } });
                var program = Regex.Match(System.Text.Encoding.UTF8.GetString(bytes), @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
                if (program.Success)
                    Set("gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = program.Groups[1].Value, spawnRate = 1, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject(names[column]);
                owner.transform.position = Place(column);
                owner.SetActive(false);
                effects.Add(owner);
                var component = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(component.ConfigureForSession(asset, bindings) == NativeResult.Ok, names[column] + ": configure: " + component.LastError);
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, names[column] + ": play: " + component.LastError);
            }
            frame = 0;
        }

        private static void Step()
        {
            try
            {
                if (++frame < 150) return; // two particles in each column
                Look(true);
                Look(false);
                if (gpuChain) { Begin(false); return; }
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        private static void Look(bool inFront)
        {
            material.SetVector("_ToLight", new Vector3(.3f, .3f, inFront ? -1 : 1));
            foreach (var shared in Resources.FindObjectsOfTypeAll<Material>()) // the sprites draw with a shared copy
                if (shared.shader == material.shader) shared.SetVector("_ToLight", material.GetVector("_ToLight"));
            camera.Render();
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var pixels = new Texture2D(target.width, target.height, TextureFormat.RGBAFloat, false, true);
            pixels.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
            pixels.Apply();
            RenderTexture.active = previous;
            LiberaTestCapture.Save(pixels, (inFront ? "light-in-front" : "light-behind") + (gpuChain ? "" : "-cpu-path"));
            var lit = new int[names.Length];
            var low = Enumerable.Repeat(9f, names.Length).ToArray();
            var high = new float[names.Length];
            for (var y = 0; y < target.height; ++y)
                for (var x = 0; x < target.width; ++x)
                {
                    var value = pixels.GetPixel(x, y).g;
                    if (value < .01f) continue;
                    var at = x * names.Length / target.width;
                    ++lit[at];
                    low[at] = Math.Min(low[at], value);
                    high[at] = Math.Max(high[at], value);
                }
            Object.DestroyImmediate(pixels);
            for (var at = 0; at < names.Length; ++at)
            {
                var label = $"light {(inFront ? "in front" : "behind")}, {names[at]}{(gpuChain ? "" : " (CPU path)")}";
                report += $"{label}: {lit[at]} pixels, {low[at]:0.000} to {high[at]:0.000}\n";
                if (inFront ? lit[at] <= 400 || low[0] <= .1f || Math.Abs(low[at] - high[0]) > .01f || Math.Abs(high[at] - high[0]) > .01f : lit[at] != 0)
                    failures.Add(label + (inFront ? " is not as bright as the engine's quad" : " is lit"));
            }
        }

        private static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        private static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.EraseBool(Key);
            LiberaFxCpuSpriteGpu.Enabled = true;
            if (error != null) failures.Add(error.ToString());
            AssetDatabase.DeleteAsset(Folder);
            var result = report + (failures.Count == 0 ? "PASS: lit sprites are lit from the viewer's side\n" : "FAIL\n" + string.Join("\n", failures) + "\n");
            File.WriteAllText(ResultPath, result);
            if (failures.Count == 0) Debug.Log(result); else Debug.LogError(result);
            EditorApplication.Exit(failures.Count == 0 ? 0 : 1);
        }
    }
}
