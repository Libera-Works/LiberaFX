using System;
using System.Collections;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #602 plays the scenes of the tests that are written once for every engine (docs/design/engine-tests.md) and writes down what
    /// it read. It judges nothing: Tools/Engine-Tests.py does. LIBERAFX_ENGINE_TESTS_OUTPUT has scenes.json from the
    /// runner and gets unity.builtin/&lt;scene&gt;.json; the effects are below LIBERAFX_ENGINE_TESTS_FIXTURES.
    /// In Play mode, one frame for each step. Run LiberaFx.Unity.Editor.LiberaEngineTests.Run (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaEngineTests
    {
        [Serializable] class Scenes { public Scene[] scenes; }
        [Serializable] class Scene { public string name, effect, names; public bool manualRoot; public float[] position; public string[] cpu; public GpuSystem[] gpu; public Step[] steps; }
        [Serializable] class GpuSystem { public string role; public int capacity; }
        [Serializable] class Step { public string what, name; public int frames; public bool onlyIds; public float seconds; public float[] move, about; public float turn; }

        const string Key = "LiberaEngineTests.Active";
        static LiberaFxEffect effect;
        static Dictionary<string, string> ids;
        static IEnumerator script;
        static int lastFrame;
        static StringBuilder reads, counts;
        static readonly List<string> heard = new List<string>();
        static string Fixtures => Environment.GetEnvironmentVariable("LIBERAFX_ENGINE_TESTS_FIXTURES");

        static LiberaEngineTests() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            Time.captureFramerate = 60;
            var camera = new GameObject("Engine tests camera").AddComponent<Camera>();
            camera.transform.position = new Vector3(0, 0, -20);
            camera.tag = "MainCamera";
            script = All();
            lastFrame = Time.frameCount;
            EditorApplication.update += Next;
        }

        // One step of the script for each frame; a scene with an error ends, the others still play.
        static void Next()
        {
            if (Time.frameCount == lastFrame) return;
            lastFrame = Time.frameCount;
            try { if (script.MoveNext()) return; }
            catch (Exception error) { End(error); return; }
            End(null);
        }

        static IEnumerator All()
        {
            var output = Path.Combine(Environment.GetEnvironmentVariable("LIBERAFX_ENGINE_TESTS_OUTPUT"), "unity.builtin");
            Directory.CreateDirectory(output);
            foreach (var scene in JsonUtility.FromJson<Scenes>(File.ReadAllText(Path.Combine(output, "../scenes.json"))).scenes)
            {
                reads = new StringBuilder();
                counts = new StringBuilder();
                var wrong = "";
                var play = Play(scene);
                while (true)
                {
                    try { if (!play.MoveNext()) break; }
                    catch (Exception error) { wrong = error.Message; break; }
                    yield return null;
                }
                if (effect) UnityEngine.Object.Destroy(effect.gameObject);
                effect = null;
                File.WriteAllText(Path.Combine(output, scene.name + ".json"),
                    $"{{\"error\":{Quoted(wrong)},\"reads\":{{{reads}}},\"frames\":{{{counts}}}}}");
                yield return null;
            }
        }

        static IEnumerator Play(Scene scene)
        {
            var names = Path.Combine(Fixtures, scene.names);
            if (!File.Exists(names) && scene.cpu.Length > 0) throw new FileNotFoundException("no names", names);
            ids = (File.Exists(names) ? File.ReadAllLines(names) : Array.Empty<string>()).Select(line => line.Trim().Split(' ')).Where(words => words.Length == 2 || words[0] != "")
                .ToDictionary(words => words.Length == 1 ? "node" : words[0], words => words[^1]);
            var bytes = File.ReadAllBytes(Path.Combine(Fixtures, scene.effect));
            if (scene.manualRoot) bytes[28] = 0;
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings,
                scene.gpu.Where(system => ids.ContainsKey(system.role))
                    .Select(system => new LiberaFxUnityGpuProgramBinding { nodeId = ids[system.role], spawnRate = 0, sizeScale = 1 }).ToArray());
            var owner = new GameObject(scene.name);
            owner.transform.position = Vector(scene.position);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings), "Configure");
            heard.Clear();
            effect.SignalReceived += item => { if (item.InstanceId == 0) heard.Add(item.Name); };
            owner.SetActive(true);
            Require(effect.Play(), "Play");
            var steps = 0;
            foreach (var step in scene.steps)
                switch (step.what)
                {
                    case "step":
                        for (var frame = 0; frame < step.frames; ++frame)
                        {
                            if (step.move != null && step.move.Length == 3)
                            {
                                owner.transform.position += owner.transform.rotation * Vector(step.move);
                                owner.transform.rotation *= Quaternion.AngleAxis(step.turn, Vector(step.about).normalized);
                            }
                            yield return null;
                            ++steps;
                            if (effect.IsPlaying && Math.Abs(effect.EffectTime * 60 - steps) > .01)
                                throw new InvalidOperationException($"{steps} frames are {effect.EffectTime} s of the effect. {effect.LastError}");
                        }
                        break;
                    case "finish": Require(effect.Finish(step.seconds), "Finish"); break;
                    case "stop": Require(effect.Stop(), "Stop"); break;
                    case "signal": Require(effect.SendSignal(step.name), "Signal " + step.name); break;
                    case "untilFinished":
                        var frames = 0;
                        for (; effect.State != LiberaFxEffectState.Finished && frames < step.frames; ++frames) yield return null;
                        counts.Append(counts.Length > 0 ? "," : "").Append($"{Quoted(step.name)}:{frames}");
                        break;
                    case "read": Read(scene, step); break;
                    default: throw new InvalidOperationException("This player does not know the step " + step.what);
                }
        }

        static void Read(Scene scene, Step step)
        {
            var alive = effect.IsPlaying;
            var systems = new List<string>();
            var births = new List<string>();
            foreach (var role in scene.cpu)
            {
                if (!alive) { systems.Add(Quoted(role) + ":[]"); continue; }
                var node = new NativeSignal(ids[role]).Id;
                Require(effect.InspectCpuParticleCount(node, out var count), "Count the CPU particles");
                var rows = new List<string>();
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect.InspectCpuParticle(node, index, out var cpu), "Read a CPU particle");
                    rows.Add(step.onlyIds ? Row(cpu.id) : Row(cpu.id, cpu.PositionX, cpu.PositionY, cpu.PositionZ, cpu.ColorR, cpu.ColorG, cpu.ColorB, cpu.ColorA, cpu.SizeX, cpu.SizeY));
                }
                systems.Add($"{Quoted(role)}:[{string.Join(",", rows)}]");
            }
            var gpuSystems = new List<string>();
            var left = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>().ToList();
            foreach (var system in scene.gpu)
            {
                if (!alive) { gpuSystems.Add(Quoted(system.role) + ":[]"); continue; }
                var gpu = left.FirstOrDefault(item => system.capacity == 0 || item.Capacity == system.capacity);
                if (gpu == null) throw new InvalidOperationException($"no GPU system of {system.capacity} particles");
                left.Remove(gpu);
                if (gpu.HasEventSpawn)
                {
                    var words = gpu.ReadSpawnStateForTest();
                    births.Add($"{Quoted(system.role)}:[{words[3]},{words[8]},{words[5]}]");
                }
                var particles = new LiberaGpuParticle[gpu.Capacity];
                gpu.ReadbackForDiagnostics(particles);
                var rows = new List<string>();
                for (var slot = 0; slot < particles.Length; ++slot)
                {
                    if (!particles[slot].Alive) continue;
                    var (p, c, s, v) = (particles[slot].Position, particles[slot].Color, particles[slot].Size, particles[slot].Velocity);
                    rows.Add(step.onlyIds ? Row(slot + 1) : Row(slot + 1, p.x, p.y, p.z, c.x, c.y, c.z, c.w, s.x, s.y, v.x, v.y, v.z));
                }
                gpuSystems.Add($"{Quoted(system.role)}:[{string.Join(",", rows)}]");
            }
            reads.Append(reads.Length > 0 ? "," : "")
                .Append($"{Quoted(step.name)}:{{\"playing\":{(alive ? "true" : "false")},\"heard\":[{string.Join(",", heard.Select(Quoted))}],\"births\":{{{string.Join(",", births)}}},\"cpu\":{{{string.Join(",", systems)}}},\"gpu\":{{{string.Join(",", gpuSystems)}}}}}");
        }

        static string Row(params double[] values) => "[" + string.Join(",", values.Select(value => value.ToString("R", CultureInfo.InvariantCulture))) + "]";

        static string Quoted(string text) => "\"" + text.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("\r", "").Replace("\n", "\\n") + "\"";

        static Vector3 Vector(float[] numbers) => new Vector3(numbers[0], numbers[1], numbers[2]);

        static void Require(NativeResult result, string what)
        {
            if (result != NativeResult.Ok) throw new InvalidOperationException($"{what}: {result}. {effect.LastError}");
        }

        static void End(Exception error)
        {
            EditorApplication.update -= Next;
            SessionState.EraseBool(Key);
            if (error != null) Debug.LogException(error);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
