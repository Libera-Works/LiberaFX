using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Engine Mesh Point Sets (#103), as Unreal's Libera.Runtime.PointSetEngineMesh: the GPU Point Set fixture with
    /// its sphere replaced by the Engine Mesh "/Engine/BasicShapes/Cube.Cube", bound here to Unity's 1 m cube. Every
    /// GPU particle starts on a face with the face's normal; Point Set Info counts the cube's 12 triangles.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaPointSetEngineMeshVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPointSetEngineMeshVerification
    {
        const string Key = "LiberaPointSetEngineMeshVerification.Active";
        static LiberaFxSpawnableComponent effect;
        static float startTime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "point-set-engine-mesh-verification.txt");

        static LiberaPointSetEngineMeshVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-engine-mesh.lfxp"));
                bytes[24] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var node = File.ReadAllText(Path.Combine(directory, "gpu-point-set.node.txt")).Trim();
                var camera = new GameObject("Point Set camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = node, spawnRate = 1, sizeScale = 1 } });
                var cube = UnityEngine.Object.Instantiate(Resources.GetBuiltinResource<Mesh>("Cube.fbx"));
                typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube", mesh = cube } });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Cube surface");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startTime = Time.time;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.time < startTime + 0.5f) return; // batchmode frames are short: wait in game time
            EditorApplication.update -= Check;
            try
            {
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.alive != 0).ToArray();
                Vector3 Position(LiberaGpuParticle p) => new Vector3(p.positionAge.x, p.positionAge.y, p.positionAge.z);
                Vector3 Normal(LiberaGpuParticle p) => new Vector3(p.color.x, p.color.y, p.color.z);
                float Max(Vector3 v) => Mathf.Max(Mathf.Abs(v.x), Mathf.Max(Mathf.Abs(v.y), Mathf.Abs(v.z)));
                var onFace = alive.Count(p => Max(Position(p)) > 0.499f && Max(Position(p)) < 0.501f);
                var axisNormal = alive.Count(p => Mathf.Abs(Max(Normal(p)) - 1) < 1e-3f && Mathf.Abs(Normal(p).magnitude - 1) < 1e-3f);
                var twelve = alive.Count(p => p.color.w == 12);
                var report = $"alive {alive.Length}, on a face {onFace}, axis normals {axisNormal}, 12 triangles {twelve}";
                if (alive.Length > 0) report += $", particle 0 {Position(alive[0])} normal {Normal(alive[0])} count {alive[0].color.w}";
                report += "\n";
                Require(alive.Length == 64, "Every particle is alive: " + report);
                Require(onFace == 64, "Every particle lies on a face of the 1 m cube: " + report);
                Require(axisNormal == 64, "Normals are the cube's face normals: " + report);
                Require(twelve == 64, "Point Set Info counts the cube's 12 triangles: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity Engine Mesh Point Sets match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
