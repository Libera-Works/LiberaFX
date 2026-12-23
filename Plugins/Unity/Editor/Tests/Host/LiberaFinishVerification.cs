using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #290 Finish (docs/design/game-api.md §6), the same checks as Unreal's Libera.Runtime.Finish and Godot's
    /// finish_smoke. Fixtures: LiberaFx.Tests --finish-fixtures DIR (Tests/FinishFixtures.cs), set
    /// LIBERAFX_UNITY_FINISH_FIXTURES=DIR: finish.lfxp (a CPU and a GPU system at the root, 2 s particles, a 10 s
    /// Spawnable instance), finish-forever.lfxp (a GPU burst that never dies) and finish-auto.lfxp (a GPU burst of 0.5 s,
    /// End automatically when idle on); finish-delayed.lfxp is that burst behind On Start and a Delay of 0.5 s. Every particle writes what it reads from Finish State into its position,
    /// (side + Is Finishing, Time Since Finish, Progress), and its Render Graph shows white x (1 - Progress).
    /// finish-gpu-rockets(-auto).lfxp and finish-cpu-rockets.lfxp: 8 rockets whose deaths make 24 (GPU) or 40 (CPU) sparks.
    /// finish-launch.lfxp: a launch of 0.5 s whose own end starts a flight without an end; the Signal "hit" ends that and
    /// starts an explosion of 0.5 s.
    /// Run LiberaFx.Unity.Editor.LiberaFinishVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaFinishVerification
    {
        const string Key = "LiberaFinishVerification.Active";
        const float Side = 3;
        const int Image = 128;
        static string directory, cpuSystem, report = "";
        static Dictionary<string, string> ids;
        static LiberaFxEffect effect;
        static readonly List<string> heard = new List<string>();
        static RenderTexture target;
        static IEnumerator script;
        static int lastFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "finish-verification.txt");

        static LiberaFinishVerification() => EditorApplication.playModeStateChanged += Changed;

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
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FINISH_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_FINISH_FIXTURES.");
                ids = File.ReadAllLines(Path.Combine(directory, "finish.txt"))
                    .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2).ToDictionary(parts => parts[0], parts => parts[1]);
                cpuSystem = ids["finish.cpu"];
                Time.captureFramerate = 60; // every frame advances the effect by exactly 1/60 s
                target = new RenderTexture(Image, Image, 24, RenderTextureFormat.ARGBFloat);
                var camera = new GameObject("Finish camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -9);
                camera.tag = "MainCamera";
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = Color.black;
                camera.targetTexture = target;
                script = Script();
                lastFrame = Time.frameCount;
                EditorApplication.update += Next;
            }
            catch (Exception error) { End(error); }
        }

        // One step of the script per frame; each yield lets one frame of 1/60 s pass.
        static void Next()
        {
            try
            {
                if (Time.frameCount == lastFrame) return;
                lastFrame = Time.frameCount;
                if (script.MoveNext()) return;
                EditorApplication.update -= Next;
                File.WriteAllText(ResultPath, report + "PASS: Unity Finish waits for GPU particles, fades by Progress, keeps its time and is not Stop\n");
                End(null);
            }
            catch (Exception error) { EditorApplication.update -= Next; End(error); }
        }

        static int Steps => (int)Math.Round(effect.EffectTime * 60);

        static IEnumerator Script()
        {
            // Without a time Finish waits for the GPU particles (2 s). A second one with a time shortens that, and
            // Progress with it. Pixels: a frame's image shows the step before it was drawn.
            Play("finish");
            while (Steps < 30) yield return null;
            Particles(false, 0, 0, "before Finish");
            var bright = Brightness();
            Require(effect.Finish() == NativeResult.Ok, "Finish: " + effect.LastError);
            while (Steps < 60) yield return null;
            Require(effect.State != LiberaFxEffectState.Finished, "Finish waits for the GPU particles.");
            Particles(true, 0.5f, 0.25f, "0.5 s after Finish");
            Require(effect.Finish(1f) == NativeResult.Ok, "A second Finish with a time: " + effect.LastError);
            while (Steps < 72) yield return null;
            Particles(true, 0.7f, 0.7f / 1.5f, "after a second, shorter Finish");
            var middle = Brightness();
            while (Steps < 118) yield return null;
            var late = Brightness();
            report += $"CPU / GPU sprite brightness before {bright}, at progress 0.47 {middle}, at 0.97 {late}\n";
            Require(bright.x > 0.5f && bright.y > 0.5f && middle.x < bright.x * 0.95f && middle.y < bright.y * 0.95f &&
                late.x < 0.35f && late.y < 0.35f && Mathf.Abs(middle.x - middle.y) < 0.05f && Mathf.Abs(late.x - late.y) < 0.05f,
                "CPU and GPU sprites fade alike by Progress.");
            Require(effect.State != LiberaFxEffectState.Finished, "The effect lives until the time runs out.");
            for (var frame = 0; frame < 4; ++frame) yield return null;
            Require(effect.State == LiberaFxEffectState.Finished, "The time runs out.");
            Heard("A time that runs out", "ownerEnded", "finished");
            Done();

            // No longest lifetime: without a time the effect ends at once, with one the particles live until then.
            foreach (var seconds in new[] { -1f, 0.5f })
            {
                Play("finish-forever");
                while (Steps < 5) yield return null;
                Require(effect.Finish(seconds) == NativeResult.Ok, "Finish: " + effect.LastError);
                var frames = 0;
                for (; effect.State != LiberaFxEffectState.Finished && frames < 120; ++frames)
                {
                    if (frames == 15) Particles(true, 0.25f, 0.5f, "forever, with a time", false);
                    yield return null;
                }
                Require(Math.Abs(frames - (seconds < 0 ? 0 : 30)) <= 1, $"Finish({seconds}) ends particles that live forever after {frames} frames.");
                Heard("forever", "finished");
                Done();
            }
            // With End automatically when idle on it does not play, and the error says why.
            Load("finish-forever", true);
            var refused = effect.Play();
            Require(refused == NativeResult.UnsupportedBinary && effect.LastError != null && effect.LastError.Contains("no known longest lifetime"),
                $"End automatically when idle needs a longest lifetime: {refused}, {effect.LastError}");
            report += "Refused: " + effect.LastError + "\n";
            Done();

            // End automatically when idle plays with GPU particles at the root, waits for them and sets Finish State.
            Play("finish-auto");
            var read = false;
            var count = 0;
            for (; effect.State != LiberaFxEffectState.Finished && count < 120; ++count)
            {
                if (count == 20)
                {
                    var particles = GpuParticles();
                    read = particles.Length == 16 && particles[0].x > Side + 0.5f && particles[0].y > 0.2f && particles[0].z > 0.4f;
                }
                yield return null;
            }
            Require(read, "The GPU particles live and read Finish State while the effect ends by itself.");
            Require(count >= 30 && count <= 34, $"The automatic end waits for 0.5 s particles ({count} frames).");
            Heard("the automatic end", "finished");
            Done();

            // A Delay at the root holds the effect: the burst after it is drawn, and the effect ends with its last particle.
            Play("finish-delayed");
            int early = -1, burst = 0, length = 0;
            var drawn = 0f;
            for (; effect.State != LiberaFxEffectState.Finished && length < 180; ++length)
            {
                if (length == 25) early = GpuParticles().Length;
                if (length == 36) (burst, drawn) = (GpuParticles().Length, Brightness().y);
                yield return null;
            }
            report += $"Behind a Delay: {early} GPU particles before it, {burst} after it, brightness {drawn}, the end after {length} frames\n";
            Require(early == 0 && burst == 16 && drawn > 0.3f, "The GPU burst behind a Delay is born and drawn: " + report);
            Require(length >= 60 && length <= 65, "The effect ends with the last particle: " + report);
            Heard("the delayed burst", "finished");
            Done();

            // After Finish no spark is born from the next step on, counted on the GPU or on the CPU; the effect that ends
            // by itself still bursts. GPU rockets die every third step from 0.3 s on, so one of three steps in a row has
            // deaths waiting.
            foreach (var at in new[] { 10, 26, 27, 28 })
            {
                Play("finish-gpu-rockets");
                while (Steps < at) yield return null;
                var before = SparkBirths();
                effect.Finish();
                while (Steps < at + 40) yield return null;
                var after = SparkBirths();
                report += $"GPU sparks born up to Finish after step {at}: {before}, 40 steps later {after}\n";
                Require(before == after && (before == 0) == (at == 10) && before < 192 && effect.State != LiberaFxEffectState.Finished,
                    "GPU rockets in the air at Finish do not burst: " + report);
                Done();
            }
            Play("finish-gpu-rockets-auto");
            var births = 0u;
            var ending = 0;
            for (; effect.State != LiberaFxEffectState.Finished && ending < 400; ++ending)
            {
                if (ending == 60) births = SparkBirths();
                yield return null;
            }
            report += $"Ending by itself: {births} GPU sparks born, {ending} frames\n";
            Require(births == 192 && ending >= 242 && ending <= 246, "An effect that ends by itself still bursts, and waits for the sparks: " + report);
            Done();
            foreach (var finishing in new[] { false, true })
            {
                Play("finish-cpu-rockets");
                while (Steps < 20) yield return null;
                if (finishing) effect.Finish();
                var sparks = 0u;
                for (var frame = 0; frame < 20; ++frame)
                {
                    yield return null;
                    if (effect.State != LiberaFxEffectState.Finished && effect.InspectCpuParticleCount(new NativeSignal(ids["finish-cpu-rockets.sparks"]).Id, out var now) == NativeResult.Ok)
                        sparks = Math.Max(sparks, now);
                }
                report += $"CPU sparks, Finish called {finishing}: {sparks}\n";
                Require(sparks == (finishing ? 0u : 320u), "CPU rockets burst, and not after Finish: " + report);
                Done();
            }

            // End automatically when idle: the launch's own end starts the flight, the game's Signal ends that, and the
            // effect is over with the explosion. It neither ends nor refuses the Signal before.
            Play("finish-launch");
            while (Steps < 90 && effect.State != LiberaFxEffectState.Finished) yield return null;
            Require(effect.State != LiberaFxEffectState.Finished && heard.Count == 0, "The flight goes on until the Signal.");
            Require(effect.SendSignal("hit") == NativeResult.Ok, "The effect takes the game's Signal: " + effect.LastError);
            var explosion = 0;
            for (; effect.State != LiberaFxEffectState.Finished && explosion < 120; ++explosion) yield return null;
            report += $"The effect ends {explosion} frames after the Signal\n";
            Require(explosion >= 29 && explosion <= 33, "The explosion plays, then the effect ends: " + report);
            Heard("the launched loop", "finished");
            Done();

            // The same effect ended by Finish(0), by Stop, and by Stop while it finishes.
            Play("finish");
            while (Steps < 5) yield return null;
            effect.Finish(0f);
            yield return null;
            Require(effect.State == LiberaFxEffectState.Finished, "Finish(0) finishes the effect.");
            Heard("Finish(0)", "ownerEnded", "finished");
            Done();
            Play("finish");
            while (Steps < 5) yield return null;
            effect.Stop();
            yield return null;
            Heard("Stop");
            Done();
            Play("finish");
            while (Steps < 5) yield return null;
            effect.Finish(1f);
            while (Steps < 10) yield return null;
            effect.Stop();
            yield return null;
            Heard("Stop during a Finish", "ownerEnded");
            Done();
        }

        static void Load(string name, bool automatic = false)
        {
            heard.Clear();
            var bytes = File.ReadAllBytes(Path.Combine(directory, name + ".lfxp"));
            if (automatic) bytes[28] = 1; // the package of finish-auto, with particles that live forever
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var systems = name.StartsWith("finish-cpu") || name == "finish-launch" ? new string[0] : name.Contains("rockets") ? new[] { ".rockets", ".sparks" } : new[] { ".gpu" };
            Set(bindings, "gpuPrograms", systems.Select(system => new LiberaFxUnityGpuProgramBinding
                { nodeId = ids[name + system], spawnRate = name == "finish" ? 30 : 0, sizeScale = 1 }).ToArray());
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            effect.SignalReceived += item => { if (item.InstanceId == 0) heard.Add(item.Name); };
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
            owner.SetActive(true);
        }

        static void Play(string name)
        {
            Load(name);
            Require(effect.Play() == NativeResult.Ok, $"Play {name}: {effect.LastError}");
        }

        static void Done()
        {
            effect.Stop();
            UnityEngine.Object.DestroyImmediate(effect.gameObject);
        }

        static uint SparkBirths() => effect.GetComponentsInChildren<LiberaGpuParticleRuntime>().Single(gpu => gpu.HasEventSpawn).ReadSpawnStateForTest()[3];

        static Vector3[] GpuParticles()
        {
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, "The effect runs one GPU system.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            return particles.Where(particle => particle.Alive).Select(particle => particle.Position).ToArray();
        }

        // Every CPU and GPU particle read (finishing, time, progress).
        static void Particles(bool finishing, float time, float progress, string when, bool cpu = true)
        {
            var offset = new Vector3(finishing ? 1 : 0, time, progress);
            var gpu = GpuParticles();
            var worst = gpu.Select(position => Vector3.Distance(position, new Vector3(Side, 0, 0) + offset)).DefaultIfEmpty().Max();
            var count = 0u;
            if (cpu)
            {
                var id = new NativeSignal(cpuSystem).Id;
                Require(effect.InspectCpuParticleCount(id, out count) == NativeResult.Ok && count > 0, "Read the CPU particles.");
                for (var index = 0u; index < count; ++index)
                {
                    Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a CPU particle.");
                    worst = Mathf.Max(worst, Vector3.Distance(new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ),
                        new Vector3(-Side, 0, 0) + offset));
                }
            }
            report += $"{when}: CPU {count}, GPU {gpu.Length} particles, worst distance from (finishing, time, progress) = {offset}: {worst:G4}\n";
            Require(gpu.Length > 0 && worst < 1e-3f, when + ": CPU and GPU particles read the same Finish State.");
        }

        // The brightest pixel of each half of the last drawn frame: one holds the CPU sprites, the other the GPU ones.
        static Vector2 Brightness()
        {
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Image, Image, TextureFormat.RGBAFloat, false);
            image.ReadPixels(new Rect(0, 0, Image, Image), 0, 0);
            RenderTexture.active = previous;
            var pixels = image.GetPixels();
            UnityEngine.Object.DestroyImmediate(image);
            var result = Vector2.zero;
            for (var index = 0; index < pixels.Length; ++index)
            {
                if (index % Image < Image / 2) result.x = Mathf.Max(result.x, pixels[index].r);
                else result.y = Mathf.Max(result.y, pixels[index].r);
            }
            return result;
        }

        static void Heard(string what, params string[] expected) =>
            Require(heard.SequenceEqual(expected), $"{what}: the game hears [{string.Join(", ", expected)}], not [{string.Join(", ", heard)}].");

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void End(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
