using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// World Field in Unity (#82 W2/W6-1, W8): the Crystal (origin) and the Aura (x = 3) share one native
    /// frame in Play Mode; the Crystal's CPU particle reads Ki from the Aura and its GPU particle reads the
    /// same Ki through the uploaded bindings. Same expectations as Unreal's Libera.Runtime.WorldField.
    /// Fixtures: dotnet run --project Tests -- --world-field-fixtures DIR; set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaWorldFieldVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaWorldFieldVerification
    {
        const string Key = "LiberaWorldFieldVerification.Active";
        static LiberaFxSpawnableComponent[] effects;
        static string[] systems;
        static int startFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "world-field-verification.txt");

        static LiberaWorldFieldVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES.");
                var lines = File.ReadAllLines(Path.Combine(directory, "world-field.txt"));
                var gpuNodes = File.ReadAllLines(Path.Combine(directory, "world-field-gpu.txt"))
                    .Select(line => line.Split(' ')).ToDictionary(parts => parts[0], parts => parts[1]);
                Require(lines.Length == 2, "Two World Field fixtures.");
                effects = new LiberaFxSpawnableComponent[2];
                systems = new string[2];
                var camera = new GameObject("World Field camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(1.5f, 0, -10);
                camera.tag = "MainCamera";
                for (var i = 0; i < 2; ++i)
                {
                    var parts = lines[i].Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                    var bytes = File.ReadAllBytes(Path.Combine(directory, parts[1]));
                    bytes[24] = 0; // Root GPU particles (the Crystal's) need a manually ended root, as on Unreal.
                    var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    if (gpuNodes.TryGetValue(parts[0], out var gpuNode))
                    {
                        Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = gpuNode,
                            spawnRate = 1, sizeScale = 1 } });
                    }
                    var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                    asset.SetPackageBytes(bytes);
                    var owner = new GameObject(parts[0]);
                    owner.transform.position = new Vector3(3 * i, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxSpawnableComponent>();
                    Require(effects[i].ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + parts[0] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + parts[0] + ": " + effects[i].LastError);
                    // The owner's transform reaches the effect only through its Owner Matrix (#92): the fixture
                    // wires it, and the host value is set from the owner (Ok when the package has no Owner Matrix).
                    Require(effects[i].SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix " + parts[0] + ": " + effects[i].LastError);
                    systems[i] = parts[2];
                }
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 6) return;
            EditorApplication.update -= Check;
            try
            {
                foreach (var effect in effects)
                    Require(effect.LastSimulationBatchSize == 2, "Both effects share one native frame: " + effect.LastSimulationBatchSize + " " + effect.LastError);
                var ki = Color(effects[0], systems[0], 1);
                var closer = Color(effects[1], systems[1], 1);
                var farther = Color(effects[1], systems[1], 2);
                var report = $"Crystal Ki {ki}; Aura pull {closer} / {farther}\n";
                Require(Near(ki.x, 1 - 4 / 4.5) && Near(ki.y, 1) && Near(ki.z, 4) && Near(ki.w, 1), "Crystal sees the nearest Aura particle 4 away: " + report);
                Require(Near(closer.x, -1.2) && Near(closer.y, 0) && Near(closer.w, .6), "Near Aura particle is pulled with weight 0.6: " + report);
                Require(Near(farther.x, -1) && Near(farther.w, .5), "Far Aura particle is pulled with weight 0.5: " + report);
                var gpu = effects[0].GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The Crystal runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.alive != 0).ToArray();
                Require(alive.Length > 0, "A GPU particle is alive.");
                var color = alive[0].color;
                report += $"GPU Ki {color}, nearest x {alive[0].sizeRotation.x}\n";
                Require(Mathf.Abs(color.x - (float)ki.x) < 1e-4f && Mathf.Abs(color.y - (float)ki.y) < 1e-4f &&
                    Mathf.Abs(color.z - (float)ki.z) < 1e-4f && Mathf.Abs(color.w - (float)ki.w) < 1e-4f &&
                    Mathf.Abs(alive[0].sizeRotation.x - 4) < 1e-4f, "GPU and CPU read the same Ki: " + report);
                // Field kinds (docs/design/field-kinds.md): Size.y = Force x of Kinds = (Noise x Bounds) + Slope, as the CPU computes it.
                var kindsExpected = double.Parse(File.ReadAllText(Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES"), "world-field-kinds.txt")).Trim(),
                    System.Globalization.CultureInfo.InvariantCulture);
                report += $"GPU Kinds force x {alive[0].sizeRotation.y}, CPU {kindsExpected}\n";
                Require(Math.Abs(alive[0].sizeRotation.y - kindsExpected) < 1e-3, "GPU reads the Field kinds as the CPU does: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity World Field shared frame, Crystal/Aura reads and GPU Ki match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static Vector4d Color(LiberaFxSpawnableComponent effect, string system, ulong id)
        {
            var nodeId = new NativeSignal(system).Id;
            Require(effect.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok, "Read CPU particle count.");
            for (var index = 0u; index < count; ++index)
                if (effect.InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok && particle.Id == id)
                    return new Vector4d(particle.ColorR, particle.ColorG, particle.ColorB, particle.ColorA);
            throw new InvalidOperationException("Particle " + id + " of " + system + " is not alive.");
        }

        readonly struct Vector4d
        {
            public readonly double x, y, z, w;
            public Vector4d(double x, double y, double z, double w) { this.x = x; this.y = y; this.z = z; this.w = w; }
            public override string ToString() => $"({x:F6}, {y:F6}, {z:F6}, {w:F6})";
        }

        static bool Near(double value, double expected) => Math.Abs(value - expected) < 1e-6;
        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);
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
