using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU Event Points (#175, docs/design/event-points.md §6), same expectations as Godot's gpu_event_points_smoke and
    /// Unreal's Libera.Runtime.GpuEventPoints: gpu-event-points.lfxp's GPU "Sparks" (16 still sparks at (0.25 i - 2, 1, 0))
    /// fire Emit Event once older than 0.1 s and die at 0.2 + 0.01 i s; "Spark deaths" and "Spark emits" are their Event
    /// Points; GPU "Copy" moves particle i onto the i-th death + (0, 1, 0); CPU "Echo" spawns on the read-back deaths.
    /// Checks, every frame (60 fps game time): each snapshot region equals Core's reference
    /// (libera_gpu_point_set_reference_particles with the kinds, over the read-back Events copies) word for word; every
    /// spark dies exactly once at its own position; Emit Event copies appear; Copy ends on a death + (0, 1, 0); only Spark
    /// deaths is read back; Echo spawns.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuEventPointsVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuEventPointsVerification
    {
        const string Key = "LiberaGpuEventPointsVerification.Active";
        const int Sparks = 16, Frames = 90;
        static LiberaFxSpawnableComponent effect;
        static string sparksId, copyId, echoId;
        static int startFrame, lastFrame, emitted;
        static readonly Dictionary<int, int> Died = new();
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-event-points-verification.txt");

        static LiberaGpuEventPointsVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var nodes = File.ReadAllLines(Path.Combine(directory, "gpu-event-points.nodes.txt"))
                    .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2)
                    .ToDictionary(parts => parts[0], parts => parts[1]);
                sparksId = nodes["Sparks"];
                copyId = nodes["Copy"];
                echoId = nodes["Echo"];
                // Fixed 60 fps game time: batchmode frames are far shorter, and the sparks die by game time.
                Time.captureFramerate = 60;
                var camera = new GameObject("Event Points camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[]
                {
                    new LiberaFxUnityGpuProgramBinding { nodeId = sparksId, spawnRate = 0, sizeScale = 1 },
                    new LiberaFxUnityGpuProgramBinding { nodeId = copyId, spawnRate = 0, sizeScale = 1 }
                });
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-event-points.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("GPU Event Points");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = lastFrame = Time.frameCount;
                Died.Clear();
                emitted = 0;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static LiberaGpuParticleRuntime GpuSystem(string nodeId)
        {
            var found = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>()
                .Where(gpu => gpu.gameObject.name.EndsWith(nodeId, StringComparison.OrdinalIgnoreCase)).ToArray();
            Require(found.Length == 1, "The effect runs one GPU system " + nodeId + ".");
            return found[0];
        }

        static void Check()
        {
            try
            {
                if (Time.frameCount == lastFrame) return; // once a frame: the copies of that frame's steps
                lastFrame = Time.frameCount;
                var sparks = GpuSystem(sparksId);
                Require(sparks.PointSetPublishCount == 2, "Sparks publishes two Point Sets: " + sparks.PointSetPublishCount);
                var deaths = Publish(sparks, 1);
                var emits = Publish(sparks, 2);
                var copies = new LiberaGpuParticle[sparks.Capacity * 2];
                foreach (var publish in new[] { deaths, emits })
                {
                    sparks.SnapshotEventsForTest(publish, copies);
                    var region = Read(publish);
                    Require(NativeInstance.ReferencePointSetParticles(copies, publish.Payload.points, out var reference, publish.Payload.events) == NativeResult.Ok,
                        "Core's Event Points reference.");
                    Compare($"frame {Time.frameCount - startFrame} events {publish.Payload.events}", region, reference, publish.Payload.points);
                    if (publish == emits)
                    {
                        emitted += (int)region[0];
                        continue;
                    }
                    for (var index = 0; index < region[0]; ++index)
                    {
                        var at = new Vector3(Float(region[8 + index * 3]), Float(region[9 + index * 3]), Float(region[10 + index * 3]));
                        var spark = Mathf.RoundToInt((at.x + 2f) / 0.25f);
                        Require(spark >= 0 && spark < Sparks && (at - new Vector3(0.25f * spark - 2f, 1, 0)).magnitude < 1e-4f,
                            $"Death {index} is a spark: {at}");
                        Died[spark] = Died.TryGetValue(spark, out var count) ? count + 1 : 1;
                    }
                }
                if (Time.frameCount - startFrame < Frames) return;
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, Verify(sparks, deaths, emits) + "PASS: Unity GPU Event Points match Core's reference\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static string Verify(LiberaGpuParticleRuntime sparks, LiberaGpuPointSetPublish deaths, LiberaGpuPointSetPublish emits)
        {
            var report = $"deaths seen: {string.Join(", ", Died.OrderBy(pair => pair.Key).Select(pair => $"{pair.Key}x{pair.Value}"))}; " +
                $"Emit Event points seen {emitted}\n";
            Require(Died.Count == Sparks && Died.Values.All(count => count == 1), "Every spark dies exactly once: " + report);
            Require(emitted >= Sparks, "Emit Event points appear: " + report);
            var copy = GpuSystem(copyId);
            var copied = new LiberaGpuParticle[copy.Capacity];
            copy.ReadbackForDiagnostics(copied);
            var at = (Vector3)copied[0].positionAge;
            var spark = Mathf.RoundToInt((at.x + 2f) / 0.25f);
            report += $"Copy particle 0 at {at}\n";
            Require((at - new Vector3(0.25f * spark - 2f, 2, 0)).magnitude < 1e-4f, "Copy particle 0 sits on a death + (0, 1, 0): " + report);
            report += $"readback: deaths {deaths.ReadbackRequests} requests, {deaths.HandOffs} hand-offs; emits {emits.ReadbackRequests} requests\n";
            Require(deaths.HandOffs > 0 && emits.ReadbackRequests == 0, "Only Spark deaths is read back: " + report);
            Require(effect.InspectCpuParticleCount(new NativeSignal(echoId).Id, out var echoes) == NativeResult.Ok, "Read Echo's particle count.");
            report += $"Echo: {echoes} CPU particles\n";
            Require(echoes > 0, "CPU Echo spawns on the read-back deaths: " + report);
            return report;
        }

        static LiberaGpuPointSetPublish Publish(LiberaGpuParticleRuntime sparks, uint events)
        {
            for (var index = 0; index < sparks.PointSetPublishCount; ++index)
                if (sparks.PointSetPublish(index).Payload.events == events) return sparks.PointSetPublish(index);
            throw new InvalidOperationException("Sparks publishes no Event Points of kind " + events + ".");
        }

        static float Float(uint word) => BitConverter.Int32BitsToSingle((int)word);

        static uint[] Read(LiberaGpuPointSetPublish publish)
        {
            var words = new uint[publish.Payload.regionWords];
            publish.Region.GetData(words);
            return words;
        }

        // Word for word: the header exactly, the written points' words as floats within 1e-5. Past the written points
        // readers stop at the count, and the region keeps older rows there.
        static void Compare(string name, uint[] gpu, uint[] reference, uint capacity)
        {
            Require(gpu.Length == reference.Length, $"{name}: region sizes {gpu.Length} and {reference.Length}.");
            for (var index = 0; index < gpu.Length; ++index)
            {
                if (gpu[index] == reference[index] || index >= 8 && !Used(index, capacity, gpu[0])) continue;
                var a = Float(gpu[index]);
                var b = Float(reference[index]);
                Require(index >= 8 && Math.Abs(a - b) <= 1e-5f * Math.Max(1f, Math.Abs(b)),
                    $"{name} matches Core's reference word for word (word {index}: {gpu[index]:X8} vs {reference[index]:X8}).");
            }
        }

        // Whether a column word (Position 3, Normal 3, Tangent 4, UV0 2, UV1 2, Color 4, each `capacity` points long)
        // belongs to one of the first `written` points.
        static bool Used(int word, uint capacity, uint written)
        {
            var at = (uint)word - 8;
            var start = 0u;
            foreach (var width in new uint[] { 3, 3, 4, 2, 2, 4 })
            {
                if (at < start + width * capacity) return (at - start) / width < written;
                start += width * capacity;
            }
            return false;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
