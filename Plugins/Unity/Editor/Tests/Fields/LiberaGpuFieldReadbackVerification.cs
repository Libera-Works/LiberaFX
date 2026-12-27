using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU particles as World Field sources in Unity (#82 W8-5): a GPU-only effect tagged Ki.Spark at x = 2 keeps
    /// four GPU particles at its origin; the Crystal (CPU, origin) collects Ki within 4.5. The GPU reduces its
    /// particles to coarse cells and reads them back with AsyncGPUReadback, so a few frames later the Crystal
    /// counts one point about 2 away. Same expectations as Unreal's Libera.Runtime.GpuFieldReadback.
    /// Fixtures: dotnet run --project Tests -- --world-field-fixtures DIR; set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuFieldReadbackVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuFieldReadbackVerification
    {
        const string Key = "LiberaGpuFieldReadbackVerification.Active";
        const double LimitSeconds = 60; // only stops a run whose readback never lands; a busy machine plays many frames before
        static LiberaFxEffect[] effects;
        static string crystalSystem;
        static int startFrame;
        static double startRealtime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-field-readback-verification.txt");

        static LiberaGpuFieldReadbackVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var lines = File.ReadAllLines(Path.Combine(directory, "gpu-field.txt"));
                Require(lines.Length == 2, "Two GPU Field fixtures.");
                // #377: the third is a parent with a placed effect: name, file, Crystal, GPU Particle nodes.
                var placed = File.ReadAllText(Path.Combine(directory, "gpu-field-placed.txt")).Trim().Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                Require(placed.Length == 6, "gpu-field-placed.txt names the fixture.");
                placedCrystal = placed[2];
                // The fourth has two placed effects, one with fluids and one whose GPU particles read its Field: name, file, Crystal, Outside, GPU Particle.
                var fluids = File.ReadAllText(Path.Combine(directory, "fluid-field-placed.txt")).Trim().Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                Require(fluids.Length == 5, "fluid-field-placed.txt names the fixture.");
                (farCrystal, outside) = (fluids[2], fluids[3]);
                lines = new[] { lines[0], lines[1], placed[0] + " " + placed[1] + " " + placed[3], fluids[0] + " " + fluids[1] + " " + fluids[4] };
                var camera = new GameObject("GPU Field camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(1, 0, -10);
                camera.tag = "MainCamera";
                effects = new LiberaFxEffect[4];
                for (var i = 0; i < 4; ++i)
                {
                    var parts = lines[i].Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                    Require(parts.Length == 3, "Fixture line has name, file and node.");
                    var bytes = File.ReadAllBytes(Path.Combine(directory, parts[1]));
                    bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                    var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    if (i == 0) crystalSystem = parts[2];
                    else
                    {
                        Set(bindings, "gpuPrograms", (i == 2 ? placed.Skip(3) : new[] { parts[2] }).Select(id =>
                            new LiberaFxUnityGpuProgramBinding { nodeId = id, spawnRate = 1, sizeScale = 1 }).ToArray());
                    }
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(bytes);
                    var owner = new GameObject(parts[0]);
                    owner.transform.position = new Vector3(i == 1 ? 2 : 0, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxEffect>();
                    Require(effects[i].ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + parts[0] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + parts[0] + ": " + effects[i].LastError);
                    // The owner's transform reaches the effect only through its Owner Matrix (#92): the fixture
                    // wires it, and the host value is set from the owner (Ok when the package has no Owner Matrix).
                    Require(effects[i].SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix " + parts[0] + ": " + effects[i].LastError);
                }
                startFrame = Time.frameCount;
                startRealtime = EditorApplication.timeSinceStartup;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                foreach (var effect in effects)
                    Require(string.IsNullOrEmpty(effect.LastError), effect.name + " has no error: " + effect.LastError);
                var nodeId = new NativeSignal(crystalSystem).Id;
                var frames = Time.frameCount - startFrame;
                if (effects[0].InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok && count > 0 &&
                    effects[0].InspectCpuParticle(nodeId, 0, out var particle) == NativeResult.Ok && particle.ColorA >= 1 &&
                    (seenFrames < 0 ? seenFrames = frames : seenFrames) >= 0 && PlacedSettled(out var seen) && FluidsSettled())
                {
                    EditorApplication.update -= Check;
                    var report = $"Crystal Ki ({particle.ColorR:F6}, {particle.ColorG:F6}, {particle.ColorB:F6}, {particle.ColorA:F6}) after {seenFrames} frames, the placed effect from outside {seen}\n";
                    Require(seenFrames >= 2, "The readback arrives a few frames late, not at once: " + report);
                    Require(Math.Abs(particle.ColorA - 1) < 1e-6, "Four particles at one origin reduce to one point: " + report);
                    Require(Math.Abs(particle.ColorB - 2) < 0.01, "The point is about 2 away: " + report);
                    Require(Math.Abs(particle.ColorG - 1) < 1e-6, "It is inside: " + report);
                    // The Fields of an effect may grow while it plays: the buffer is made anew with more room.
                    var gpu = effects[1].GetComponentInChildren<LiberaGpuParticleRuntime>();
                    Require(gpu != null, "The second effect runs its GPU system.");
                    foreach (var words in new[] { 1000, 5000 }) gpu.SetWorldFieldData(new uint[words], words);
                    grown = gpu;
                    grownFrame = Time.frameCount;
                    Require(LiberaGpuWork.LateLoads == "", "These shaders loaded in a step, not when the effect was made:" + LiberaGpuWork.LateLoads);
                    passed = report + "PASS: Unity GPU particles reach the World Field through AsyncGPUReadback like Unreal\n";
                    EditorApplication.update += PlayOn;
                    return;
                }
                var waited = EditorApplication.timeSinceStartup - startRealtime;
                Require(waited < LimitSeconds, $"No readback brought the GPU particles to the Crystal within {waited:F0} s ({frames} frames, {count} Crystal particles alive), or the placed effect's " +
                    "GPU points and Particle Field are not its own (count 1 at 2 m expected): " + placedSeen +
                    ", or placed GPU particles do not read their own effect's Field (count 1 at 3 m expected), or placed fluids are not their effect's (count 2 expected): " + fluidsSeen);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static int seenFrames = -1;
        static string placedCrystal, placedSeen = "nothing read";

        // #377: a placed effect's GPU particles are that effect's. The outer Crystal leaves out its own effect and still counts them, and
        // the placed Particle Field over them (its box at the placed effect) blows the Mote beside them away: 1 particle, 2 m away, stays.
        static bool PlacedSettled(out string seen)
        {
            seen = placedSeen;
            var id = new NativeSignal(placedCrystal).Id;
            if (effects[2].InspectCpuParticleCount(id, out var count) != NativeResult.Ok || count == 0 ||
                effects[2].InspectCpuParticle(id, 0, out var particle) != NativeResult.Ok) return false;
            seen = placedSeen = $"count {particle.ColorA:F3} at {particle.ColorB:F4}";
            return particle.ColorA == 1 && Math.Abs(particle.ColorB - 2) < 0.01;
        }

        static string farCrystal, outside, fluidsSeen = "nothing read";

        // Placed GPU particles that find themselves in Zone, a Field of their own effect, step 1 m aside: the Crystal finds them 3 m away.
        // Outside, a particle of the parent, stands in both fluids of an effect that is placed 50 m away.
        static bool FluidsSettled()
        {
            if (!Read(farCrystal, out var near) || !Read(outside, out var wet)) return false;
            fluidsSeen = $"count {near.ColorA:F3} at {near.ColorB:F4}, fluids {wet.ColorA:F3}";
            return near.ColorA == 1 && Math.Abs(near.ColorB - 3) < 0.01 && wet.ColorA == 2;

            static bool Read(string system, out NativeCpuParticleSnapshot particle)
            {
                particle = default;
                var id = new NativeSignal(system).Id;
                return effects[3].InspectCpuParticleCount(id, out var count) == NativeResult.Ok && count > 0 &&
                    effects[3].InspectCpuParticle(id, 0, out particle) == NativeResult.Ok;
            }
        }

        static LiberaGpuParticleRuntime grown;
        static int grownFrame;
        static string passed;

        // The GPU system goes on with the larger buffer.
        static void PlayOn()
        {
            if (Time.frameCount < grownFrame + 5) return;
            EditorApplication.update -= PlayOn;
            try
            {
                foreach (var effect in effects)
                    Require(string.IsNullOrEmpty(effect.LastError), effect.name + " has no error after the World Field grew: " + effect.LastError);
                Require(grown && grown.IsConfigured && grown.IsRunning, "The GPU system runs on after the World Field grew.");
                File.WriteAllText(ResultPath, passed);
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);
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
