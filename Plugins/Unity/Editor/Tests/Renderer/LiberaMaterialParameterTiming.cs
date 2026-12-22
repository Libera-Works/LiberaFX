using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.RegularExpressions;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #300 stage 6: ms per frame of 200 effects of one template per renderer, without and with material parameters (the same
    /// fixtures as LiberaMaterialParameterVerification). It uses nothing of the parameters' own code, so an older build runs the
    /// "plain" effects for a before and after; LIBERAFX_MATERIAL_PARAMETER_PLAIN=1 makes a newer build run only those too, the
    /// same cases in the same order. Round 0 is an untimed warm-up of every case.
    /// LIBERAFX_MATERIAL_PARAMETER_FIXTURES, under the measure lock; writes material-parameter-timing.txt and exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaMaterialParameterTiming
    {
        private const string Key = "LiberaMaterialParameterTiming.Active", Folder = "Assets/LiberaFxMaterialParameterTiming";
        private const int Effects = 200, Warmup = 300, Measured = 400, Rounds = 3;
        private static readonly string[] renderers = { "cpu-sprite", "cpu-model", "gpu-sprite", "gpu-model" };
        private static readonly List<Object> owned = new List<Object>();
        private static Camera camera;
        private static string report = "";
        private static string[] packages;
        private static int run, frame;
        private static System.Diagnostics.Stopwatch clock;
        private static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "material-parameter-timing.txt");
        private static string Fixtures => Environment.GetEnvironmentVariable("LIBERAFX_MATERIAL_PARAMETER_FIXTURES");
        private static string Root => AssetDatabase.FindAssets("LiberaGpuModel").Select(AssetDatabase.GUIDToAssetPath)
            .First(path => path.EndsWith("/Runtime/LiberaGpuModel.hlsl", StringComparison.Ordinal)).Replace("/LiberaGpuModel.hlsl", "");
        private static bool Passes => File.Exists(Path.GetFullPath(Root + "/LiberaParams/Parameters.hlsl"));

        static LiberaMaterialParameterTiming() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            AssetDatabase.DeleteAsset(Folder);
            Directory.CreateDirectory(Folder);
            if (Passes) File.Copy(Path.Combine(Fixtures, "unity", "studio.hlsl"), Folder + "/studio.hlsl", true);
            foreach (var parameters in Passes ? new[] { false, true } : new[] { false })
                foreach (var kind in new[] { "cpu-model", "gpu-model", "sprite" })
                    File.WriteAllText(Folder + "/" + (parameters ? "parameters-" : "plain-") + kind + ".shader", ShaderText(kind, parameters));
            AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        private static string ShaderText(string kind, bool parameters)
        {
            var instances = kind == "sprite" ? ("LiberaSprite.hlsl", "LiberaSpriteSetup") : kind == "gpu-model" ? ("LiberaGpuModel.hlsl", "LiberaGpuModelSetup") : default;
            return "Shader \"Hidden/LiberaFxTiming/" + (parameters ? "parameters-" : "plain-") + kind + "\" { SubShader { Pass { Cull Off CGPROGRAM\n" +
                "#pragma target 4.5\n#pragma vertex vert\n#pragma fragment frag\n" +
                (instances.Item1 == null ? "" : "#pragma multi_compile_instancing\n#pragma instancing_options procedural:" + instances.Item2 + "\n") +
                "#include \"UnityCG.cginc\"\n" + (instances.Item1 == null ? "" : "#include \"" + Root + "/" + instances.Item1 + "\"\n") +
                (parameters ? "#include \"" + Folder + "/studio.hlsl\"\n" : "") +
                "struct appdata { float4 vertex : POSITION; float4 liberaRow : TEXCOORD6; UNITY_VERTEX_INPUT_INSTANCE_ID };\n" +
                "struct v2f { float4 position : SV_POSITION; nointerpolation float4 glow : TEXCOORD0; };\n" +
                "v2f vert(appdata v) { UNITY_SETUP_INSTANCE_ID(v); v2f o; o.position = UnityObjectToClipPos(v.vertex); o.glow = " +
                (parameters ? "LIBERA_PARAMETER(studio, Glow, v.liberaRow)" : "float4(1, 0.5, 0, 1)") + "; return o; }\n" +
                "float4 frag(v2f i) : SV_Target { return i.glow; }\nENDCG } } }\n";
        }

        private static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            QualitySettings.vSyncCount = 0;
            packages = renderers.SelectMany(name => Passes && Environment.GetEnvironmentVariable("LIBERAFX_MATERIAL_PARAMETER_PLAIN") != "1" ? new[] { "plain-" + name, "parameters-" + name } : new[] { "plain-" + name }).ToArray();
            QualitySettings.vSyncCount = 0;
            Time.captureFramerate = 60;
            camera = new GameObject("Material parameter timing camera").AddComponent<Camera>();
            camera.transform.position = new Vector3(0, 3, -20);
            camera.targetTexture = new RenderTexture(1280, 720, 24);
            EditorApplication.update += Step;
        }

        private static void Set(LiberaFxUnityBindingAsset bindings, string field, object value) =>
            typeof(LiberaFxUnityBindingAsset).GetField(field, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings, value);

        private static void Begin(string package)
        {
            var bytes = File.ReadAllBytes(Path.Combine(Fixtures, package + ".lfxp"));
            var shader = AssetDatabase.LoadAssetAtPath<Shader>(Folder + "/" + package.Replace("cpu-sprite", "sprite").Replace("gpu-sprite", "sprite") + ".shader");
            var material = new Material(shader);
            owned.Add(material);
            var cube = GameObject.CreatePrimitive(PrimitiveType.Cube);
            var mesh = cube.GetComponent<MeshFilter>().sharedMesh;
            Object.DestroyImmediate(cube);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            owned.Add(bindings);
            Set(bindings, "materials", new[] { new LiberaFxUnityMaterialBinding { assetIdentity = "/Game/LiberaTests/M_Parameters", material = material } });
            Set(bindings, "renderAssets", new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube",
                mesh = mesh, defaultMaterials = new[] { material } } });
            var program = Regex.Match(System.Text.Encoding.UTF8.GetString(bytes), @"""programs"":\[\{""nodeId"":""([0-9a-f-]{36})""");
            if (program.Success)
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = program.Groups[1].Value, spawnRate = 1, sizeScale = 1 } });
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            owned.Add(asset);
            asset.SetPackageBytes(bytes);
            for (var index = 0; index < Effects; ++index)
            {
                var owner = new GameObject(package);
                owned.Add(owner);
                owner.transform.position = new Vector3(index % 20 * .4f - 4, 0, index / 20);
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                if (effect.ConfigureForSession(asset, bindings) != NativeResult.Ok) throw new InvalidOperationException(package + ": " + effect.LastError);
                owner.SetActive(true);
                if (effect.Play() != NativeResult.Ok) throw new InvalidOperationException(package + ": " + effect.LastError);
            }
        }

        private static void Step()
        {
            try
            {
                var package = packages[run % packages.Length];
                if (frame == 0) Begin(package);
                if (frame == Warmup) clock = System.Diagnostics.Stopwatch.StartNew();
                camera.Render();
                if (++frame <= Warmup + Measured) return;
                var round = run / packages.Length;
                if (round > 0)
                    report += "material_parameter_timing (Unity): " + package + " x " + Effects + " round " + round + ": " +
                        (clock.Elapsed.TotalMilliseconds / Measured).ToString("F3") + " ms per frame\n";
                foreach (var item in owned) if (item) Object.DestroyImmediate(item);
                owned.Clear();
                frame = 0;
                if (++run == packages.Length * (Rounds + 1)) Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        private static void Finish(Exception error)
        {
            EditorApplication.update -= Step;
            SessionState.SetBool(Key, false);
            AssetDatabase.DeleteAsset(Folder);
            File.WriteAllText(ResultPath, (error == null ? "PASS\n" : "FAIL\n" + error + "\n") + report);
            if (error != null) Debug.LogError("Material parameter timing FAILED: " + error);
            else Debug.Log("PASS: material parameter timing\n" + report);
            EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
