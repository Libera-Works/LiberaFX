using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// World Field glue in Unity (world-layers.md §8), same expectations as Unreal's Libera.Runtime.FieldGlue:
    /// a Gust effect (origin) publishes a box of wind blowing +Y with engine physics; a Pebble effect (x = 4)
    /// collects the sphere a Libera Field Source registers at (5, 0, 0); a Libera Field Receiver queries the wind.
    /// Actor Field (#100, actor-field.md): the Hand has strength 0.5 and Channels; the Pebble effect's Spinner (CPU) and
    /// its GPU particle read the Around push at x = 6 and must agree (field-actor.txt); ignored effects, bones and Enabled.
    /// Fixtures: CommentImageSmokeTests --world-field-fixtures DIR (field-glue.txt); set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaFieldGlueVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFieldGlueVerification
    {
        const string Key = "LiberaFieldGlueVerification.Active";
        static LiberaFxEffect[] effects;
        static string pebbleSystem, spinnerSystem;
        static LiberaFxFieldSource hand;
        static LiberaFxFieldReceiver receiver;
        static int startFrame, stage;
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "field-glue-verification.txt");

        static LiberaFieldGlueVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var lines = File.ReadAllLines(Path.Combine(directory, "field-glue.txt"));
                Require(lines.Length == 2, "Two field glue fixtures.");
                // field-actor.txt: "spinner <system>" and "gpu <GPU Particle node>" of the Pebble effect.
                var actor = File.ReadAllLines(Path.Combine(directory, "field-actor.txt"))
                    .Select(line => line.Split(' ')).ToDictionary(parts => parts[0], parts => parts[1]);
                spinnerSystem = actor["spinner"];
                var camera = new GameObject("Field glue camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(2, 0, -10);
                camera.tag = "MainCamera";
                effects = new LiberaFxEffect[2];
                for (var i = 0; i < 2; ++i)
                {
                    var parts = lines[i].Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
                    var bytes = File.ReadAllBytes(Path.Combine(directory, parts[1]));
                    var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    if (i == 1)
                    {
                        bytes[28] = 0; // Root GPU particles (the Pebble's) need a manually ended root, as on Unreal.
                        Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = actor["gpu"], spawnRate = 1, sizeScale = 1 } });
                    }
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(bytes);
                    var owner = new GameObject(parts[0]);
                    owner.transform.position = new Vector3(i == 0 ? 0 : 4, 0, 0);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxEffect>();
                    Require(effects[i].ConfigureForSession(asset, bindings) == NativeResult.Ok,
                        "Configure " + parts[0] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + parts[0] + ": " + effects[i].LastError);
                    // The owner's transform reaches the effect only through its Owner Matrix (#92): the fixture
                    // wires it, and the host value is set from the owner (Ok when the package has no Owner Matrix).
                    Require(effects[i].SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix " + parts[0] + ": " + effects[i].LastError);
                    if (i == 1) pebbleSystem = parts[2];
                }
                // The Hand: a Field Source sphere of radius 0.5 at (5, 0, 0), strength 0.5, Channels (0.1, 0.2, 0.3, 0.4).
                var handObject = new GameObject("Hand");
                handObject.transform.position = new Vector3(5, 0, 0);
                hand = handObject.AddComponent<LiberaFxFieldSource>();
                hand.tags.Add("Libera.Hand.Left");
                hand.radius = .5f;
                hand.strength = .5f;
                hand.channels = new Vector4(.1f, .2f, .3f, .4f);
                // The Receiver reads the wind at x = 2 (1 outside the box: half push).
                var receiverObject = new GameObject("Receiver");
                receiverObject.transform.position = new Vector3(2, 0, 0);
                receiver = receiverObject.AddComponent<LiberaFxFieldReceiver>();
                receiver.tags.Add("Libera.Wind");
                startFrame = Time.frameCount;
                stage = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                if (stage == 0)
                {
                    if (Time.frameCount < startFrame + 6) return;
                    foreach (var effect in effects)
                        Require(effect.LastSimulationBatchSize == 2, "Both effects share one native frame: " + effect.LastSimulationBatchSize + " " + effect.LastError);
                    var wind = receiver.QueryAt(receiver.transform.position);
                    report += $"Wind at the Receiver: force {wind.force:F6} influence {wind.influence:F6} count {wind.count}\n";
                    Require(Near(wind.force.y, 1.5) && Near(wind.force.x, 0) && Near(wind.influence, .5) && wind.count == 1, "The Receiver reads the published wind: " + report);
                    Require(Near(receiver.QueryAt(new Vector3(.5f, 0, 0)).force.y, 3), "Inside the box the wind is full.");
                    Require(receiver.QueryAt(new Vector3(10, 0, 0)).count == 0, "Far away there is no wind.");
                    Require(LiberaFxSharedSimulation.LastPhysicsEventCount == 1, "One physics event: " + LiberaFxSharedSimulation.LastPhysicsEventCount);
                    var center = Color(1);
                    var next = Color(2);
                    report += $"Pebble at the Hand {center}, next to it {next}\n";
                    Require(Near(center.y, -.5) && Near(center.z, 1), "Inside the Hand: " + report);
                    // Push 2 x shape strength 0.5 x weight 0.5.
                    Require(Near(next.y, .5) && Near(next.z, 0) && Near(next.w, .5), "Next to the Hand: " + report);
                    // #100: the Spinner at x = 6 reads Spin (radius 2, strength 2, Around): weight 0.75, push 0.75 around the
                    // Hand's up axis, perpendicular to the way to the Hand; Channels x from the Hand. The GPU particle at the same
                    // place reads it on the GPU: Color = (force, influence), Size = (Channels x, Channels w).
                    var spin = Color(2, spinnerSystem);
                    var push = new Vector3(spin.x, spin.y, spin.z);
                    report += $"Spinner next to the Hand {spin}\n";
                    Require(Near(push.magnitude, .75) && Near(push.x, 0) && Near(spin.w, .1), "Around pushes along the Hand: " + report);
                    var gpu = effects[1].GetComponentsInChildren<LiberaGpuParticleRuntime>();
                    Require(gpu.Length == 1, "The Pebble runs one GPU Particle.");
                    var particles = new LiberaGpuParticle[gpu[0].Capacity];
                    gpu[0].ReadbackForDiagnostics(particles);
                    var alive = particles.Where(p => p.Alive).ToArray();
                    Require(alive.Length > 0, "A GPU particle is alive.");
                    var color = alive[0].Color;
                    report += $"GPU Spin {color}, channels x {alive[0].Size.x} w {alive[0].Size.y}\n";
                    Require(Near(color.x, push.x) && Near(color.y, push.y) && Near(color.z, push.z) && Near(color.w, .75) &&
                        Near(alive[0].Size.x, .1) && Near(alive[0].Size.y, .4), "GPU and CPU read the same Around push and Channels: " + report);
                    // Ignored Effects: the Pebble no longer sees the Hand.
                    hand.ignoredEffects.Add(effects[1]);
                    Next(1);
                    return;
                }
                if (Time.frameCount < startFrame + 3) return;
                if (stage == 1)
                {
                    var ignored = Color(2);
                    report += $"Hand ignoring the Pebble {ignored}\n";
                    Require(Near(ignored.w, 0), "An ignoring Hand is not seen: " + report);
                    // Bones: the Hand moves away, but its one bone stays at (5, 0, 0).
                    hand.ignoredEffects.Clear();
                    hand.transform.position = new Vector3(20, 0, 0);
                    var bone = new GameObject("Hand bone");
                    bone.transform.position = new Vector3(5, 0, 0);
                    hand.bones.Add(bone.transform);
                    Next(2);
                    return;
                }
                if (stage == 2)
                {
                    var posed = Color(2);
                    report += $"Hand posed by its bone {posed}\n";
                    Require(Near(posed.w, .5), "A bone places the shape: " + report);
                    hand.enabled = false;
                    Next(3);
                    return;
                }
                if (stage == 3)
                {
                    var gone = Color(2);
                    report += $"After removing the Hand {gone}\n";
                    Require(Near(gone.z, 0) && Near(gone.w, 0), "The removed Hand is gone: " + report);
                    foreach (var effect in effects) effect.Stop();
                    Next(4);
                    return;
                }
                EditorApplication.update -= Check;
                // #562: without effects the world still ages, so the Fields of the last frame are gone.
                var still = receiver.QueryAt(new Vector3(.5f, 0, 0));
                Require(still.count == 0 && still.force == Vector3.zero, $"The wind of a stopped effect is gone: count {still.count}, force {still.force:F6}.");
                File.WriteAllText(ResultPath, report + "PASS: Unity Field Source / Receiver, physics events and external shapes match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Next(int next)
        {
            startFrame = Time.frameCount;
            stage = next;
        }

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static Vector4 Color(ulong id, string system = null)
        {
            var nodeId = new NativeSignal(system ?? pebbleSystem).Id;
            Require(effects[1].InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok, "Read CPU particle count.");
            for (var index = 0u; index < count; ++index)
                if (effects[1].InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok && particle.id == id)
                    return new Vector4((float)particle.ColorR, (float)particle.ColorG, (float)particle.ColorB, (float)particle.ColorA);
            throw new InvalidOperationException("Pebble particle " + id + " is not alive.");
        }

        static bool Near(double value, double expected) => Math.Abs(value - expected) < 1e-4;
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
