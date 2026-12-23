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
    /// #161: engine-mesh-tip.lfxp emits from the tip of "/Engine/BasicShapes/Cone.Cone" only (Point Set Weight on the
    /// effect's height), bound here to a Y-up 1 m cone; every CPU particle must sit on the tip at effect (0, 0.5, 0).
    /// Run LiberaFx.Unity.Editor.LiberaPointSetEngineMeshVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPointSetEngineMeshVerification
    {
        const string Key = "LiberaPointSetEngineMeshVerification.Active";
        static LiberaFxEffect effect;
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
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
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
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Cube surface");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                CheckTip(directory);
                CheckRow(directory, cube);
                CheckFull(directory, cube);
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
                var alive = particles.Where(p => p.Alive).ToArray();
                Vector3 Position(LiberaGpuParticle p) => p.Position;
                Vector3 Normal(LiberaGpuParticle p) => new Vector3(p.Color.x, p.Color.y, p.Color.z);
                float Max(Vector3 v) => Mathf.Max(Mathf.Abs(v.x), Mathf.Max(Mathf.Abs(v.y), Mathf.Abs(v.z)));
                var onFace = alive.Count(p => Max(Position(p)) > 0.499f && Max(Position(p)) < 0.501f);
                var axisNormal = alive.Count(p => Mathf.Abs(Max(Normal(p)) - 1) < 1e-3f && Mathf.Abs(Normal(p).magnitude - 1) < 1e-3f);
                var twelve = alive.Count(p => p.Color.w == 12);
                var report = $"alive {alive.Length}, on a face {onFace}, axis normals {axisNormal}, 12 triangles {twelve}";
                if (alive.Length > 0) report += $", particle 0 {Position(alive[0])} normal {Normal(alive[0])} count {alive[0].Color.w}";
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

        // #161: the cone's tip only (CPU particles, manual time, launched at 0 m/s without gravity).
        static void CheckTip(string directory)
        {
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cone.Cone", mesh = Cone() } });
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "engine-mesh-tip.lfxp")));
            var owner = new GameObject("Cone tip");
            owner.SetActive(false);
            var tip = owner.AddComponent<LiberaFxEffect>();
            Require(tip.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure the tip effect: " + tip.LastError);
            owner.SetActive(true);
            Require(tip.Play() == NativeResult.Ok, "Play the tip effect: " + tip.LastError);
            Require(tip.AdvancePreview(1 / 60d) == NativeResult.Ok, "Advance the tip effect: " + tip.LastError);
            var nodeId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "engine-mesh-tip.system.txt")).Trim()).Id;
            Require(tip.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok, "Count the tip particles.");
            var onTip = 0;
            for (var index = 0u; index < count; ++index)
            {
                Require(tip.InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok, "Read a tip particle.");
                var position = new Vector3(particle.PositionX, particle.PositionY, particle.PositionZ);
                if (Mathf.Abs(position.y - 0.5f) < 1e-3f && new Vector2(position.x, position.z).magnitude < 1e-3f) onTip++;
                if (index == 0) Debug.Log($"TIP particle 0 {position}");
            }
            Require(count == 256 && onTip == count, $"Every particle starts on the cone's tip: {onTip} of {count}.");
            UnityEngine.Object.DestroyImmediate(owner);
        }

        // #192: three copies of the cube, 2 m along X and 4 m along Z apart, made by a Procedural Model of the Attribute Graph.
        static void CheckRow(string directory, Mesh cube)
        {
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube", mesh = cube } });
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "engine-mesh-row.lfxp")));
            var owner = new GameObject("Row of cubes");
            owner.SetActive(false);
            var row = owner.AddComponent<LiberaFxEffect>();
            Require(row.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure the row effect: " + row.LastError);
            owner.SetActive(true);
            Require(row.Play() == NativeResult.Ok, "Play the row effect: " + row.LastError);
            Require(row.AdvancePreview(1 / 60d) == NativeResult.Ok, "Advance the row effect: " + row.LastError);
            var nodeId = new NativeSignal(File.ReadAllText(Path.Combine(directory, "engine-mesh-row.system.txt")).Trim()).Id;
            Require(row.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok, "Count the row particles.");
            var copies = new int[3];
            for (var index = 0u; index < count; ++index)
            {
                Require(row.InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok, "Read a row particle.");
                var copy = Mathf.Clamp(Mathf.RoundToInt((float)particle.PositionX / 2), 0, 2);
                var place = new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ) - new Vector3(2, 0, 4) * copy;
                if (Mathf.Abs(Mathf.Max(Mathf.Abs(place.x), Mathf.Max(Mathf.Abs(place.y), Mathf.Abs(place.z))) - 0.5f) < 1e-3f) copies[copy]++;
            }
            Debug.Log("ROW particles on the copies: " + string.Join(", ", copies));
            Require(count == 256 && copies.Sum() == count && copies.Min() > 40, $"Every particle starts on a copy of the cube, and each copy has particles: {string.Join(", ", copies)} of {count}.");
            UnityEngine.Object.DestroyImmediate(owner);
        }

        // #192: too many copies for a Procedural Model: the set is empty, and the log says once why, for both components of the effect.
        static void CheckFull(string directory, Mesh cube)
        {
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube", mesh = cube } });
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "engine-mesh-full.lfxp")));
            asset.name = "Too many cubes effect";
            var told = new System.Collections.Generic.List<string>();
            void OnLog(string text, string stack, LogType type)
            {
                if (text.Contains("is empty: its Procedural Model cannot be built: with ") && text.Contains("of the Point Set 'Cube' it has too many vertices")) told.Add(text);
            }
            Application.logMessageReceived += OnLog;
            try
            {
                for (var player = 0; player < 2; ++player)
                {
                    var owner = new GameObject("Too many cubes");
                    owner.SetActive(false);
                    var full = owner.AddComponent<LiberaFxEffect>();
                    Require(full.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "Configure the effect with too many copies: " + full.LastError);
                    owner.SetActive(true);
                    Require(full.Play() == NativeResult.Ok, "Play the effect with too many copies: " + full.LastError);
                    full.Package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>(); // as after a clip: the log names the one that plays
                    for (var step = 0; step < 3; ++step)
                        Require(full.AdvancePreview(1 / 60d) == NativeResult.Ok, "Advance the effect with too many copies: " + full.LastError);
                    UnityEngine.Object.DestroyImmediate(owner);
                }
            }
            finally { Application.logMessageReceived -= OnLog; }
            Require(told.Count == 1, $"One warning says which Point Set is empty and why, not {told.Count}: {string.Join("; ", told)}");
            Require(told[0].StartsWith("LIBERA FX Too many cubes effect: "), "It names the effect that plays: " + told[0]);
        }

        // A 1 m cone standing on Unity's Y: apex (0, 0.5, 0), base ring of radius 0.5 at y = -0.5.
        static Mesh Cone()
        {
            const int sides = 16;
            var vertices = new Vector3[sides + 2];
            var triangles = new int[sides * 6];
            vertices[sides] = new Vector3(0, 0.5f, 0);
            vertices[sides + 1] = new Vector3(0, -0.5f, 0);
            for (var i = 0; i < sides; ++i)
            {
                var angle = i * Mathf.PI * 2 / sides;
                vertices[i] = new Vector3(Mathf.Cos(angle) * 0.5f, -0.5f, Mathf.Sin(angle) * 0.5f);
                var next = (i + 1) % sides;
                triangles[i * 6] = i; triangles[i * 6 + 1] = sides; triangles[i * 6 + 2] = next;
                triangles[i * 6 + 3] = i; triangles[i * 6 + 4] = next; triangles[i * 6 + 5] = sides + 1;
            }
            var mesh = new Mesh { name = "LiberaTipCone", vertices = vertices, triangles = triangles };
            mesh.RecalculateNormals();
            mesh.RecalculateTangents();
            return mesh;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
