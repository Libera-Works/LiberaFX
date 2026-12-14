using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #182 GPU Emitter Delta Matrix in Unity, same expectations as Unreal's Libera.Runtime.GpuEmitterDelta and Godot's
    /// gpu_emitter_delta_smoke: the effect's Owner Matrix is the Emitter Matrix of a CPU system and of a GPU Particle. The
    /// owner moves by one fixed local step (0.5 along its own X and a 10 degree turn about its own Y) every frame, so each
    /// simulation step has a non-identity Emitter Delta Matrix. The CPU system writes Decompose(Delta Matrix) Position and
    /// Rotation (Quaternion) into its particle; the GPU Particle does the same from emitterDeltaMatrix (Velocity =
    /// emitterDeltaPosition). GPU and CPU must agree.
    /// Fixtures: LiberaFx.Tests --emitter-delta-fixtures DIR; set LIBERAFX_UNITY_EMITTER_DELTA_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuEmitterDeltaVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuEmitterDeltaVerification
    {
        const string Key = "LiberaGpuEmitterDeltaVerification.Active";
        static LiberaFxSpawnableComponent effect;
        static string cpuSystem;
        static int startFrame;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-emitter-delta-verification.txt");

        static LiberaGpuEmitterDeltaVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_EMITTER_DELTA_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_EMITTER_DELTA_FIXTURES.");
                // emitter-delta.txt: "cpu <system>" and "gpu <GPU Particle node>".
                var ids = File.ReadAllLines(Path.Combine(directory, "emitter-delta.txt"))
                    .Select(line => line.Split(' ')).ToDictionary(parts => parts[0], parts => parts[1]);
                cpuSystem = ids["cpu"];
                var camera = new GameObject("Emitter delta camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -20);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "emitter-delta.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = ids["gpu"], spawnRate = 0, sizeScale = 1 } });
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Emitter delta");
                owner.transform.position = new Vector3(1, 2, 3);
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                Require(effect.SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                var owner = effect.transform;
                if (Time.frameCount < startFrame + 8)
                {
                    // One fixed local step per frame: half a metre along its own X and 10 degrees about its own Y.
                    owner.position += owner.right * .5f;
                    owner.rotation *= Quaternion.Euler(0, 10, 0);
                    return;
                }
                EditorApplication.update -= Check;
                var nodeId = new NativeSignal(cpuSystem).Id;
                Require(effect.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok && count > 0, "The CPU particle is alive.");
                Require(effect.InspectCpuParticle(nodeId, 0, out var cpu) == NativeResult.Ok, "Read the CPU particle.");
                var cpuPosition = new Vector3((float)cpu.PositionX, (float)cpu.PositionY, (float)cpu.PositionZ);
                var cpuQuaternion = new Vector4((float)cpu.ColorR, (float)cpu.ColorG, (float)cpu.ColorB, (float)cpu.ColorA);
                report += $"CPU delta position {cpuPosition:F6} quaternion {cpuQuaternion:F6}\n";
                Require(1 - Math.Abs(cpuQuaternion.w) > 1e-3 && cpuPosition.magnitude > .1f, "The CPU Delta Matrix turns and moves: " + report);
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.alive != 0).ToArray();
                Require(alive.Length > 0, "A GPU particle is alive.");
                var position = (Vector3)alive[0].positionAge;
                var deltaPosition = (Vector3)alive[0].velocityLifetime;
                var quaternion = alive[0].color;
                report += $"GPU delta position {position:F6} quaternion {quaternion:F6} delta position {deltaPosition:F6}\n";
                Require(Near(position.x, cpuPosition.x) && Near(position.y, cpuPosition.y) && Near(position.z, cpuPosition.z),
                    "GPU Decompose(Emitter Delta Matrix) Position matches the CPU: " + report);
                Require(Near(quaternion.x, cpuQuaternion.x) && Near(quaternion.y, cpuQuaternion.y) && Near(quaternion.z, cpuQuaternion.z) &&
                    Near(quaternion.w, cpuQuaternion.w), "GPU Rotation (Quaternion) of the delta matches the CPU: " + report);
                Require(deltaPosition.magnitude > .1f, "GPU Emitter Delta Position moves: " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU Emitter Delta Matrix matches the CPU\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static bool Near(double value, double expected) => Math.Abs(value - expected) <= 1e-4 + 1e-4 * Math.Abs(expected);
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
