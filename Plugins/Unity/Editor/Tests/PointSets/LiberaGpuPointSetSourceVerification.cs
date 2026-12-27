using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU particles and GPU topologies as Point Set sources (#140, docs/design/gpu-point-set-sources.md), same
    /// expectations as Unreal's Libera.Runtime.GpuPointSetSource: gpu-point-set-source.lfxp's GPU "Swarm" keeps 16 still
    /// particles and publishes them as "Swarm Points" and its publish-only Chain topology as "Swarm Lines"; GPU "Copy"
    /// moves particle i onto Swarm point i + (0, 0, 1) on the GPU; the CPU system "Echo" reads Swarm Points through the
    /// readback. Checks: each snapshot region equals Core's reference (libera_gpu_point_set_reference_particles /
    /// _topology over the read-back GPU buffers) word for word (floats within 1e-5), Copy follows Swarm, Swarm Points is
    /// read back and handed to the host within a few frames, Swarm Lines never is.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuPointSetSourceVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuPointSetSourceVerification
    {
        const string Key = "LiberaGpuPointSetSourceVerification.Active";
        // #228: AsyncGPUReadback latency in frames grows when the machine is loaded (frame 3-4 alone, 9 seen while
        // other engines built), so the check waits for the hand-off instead of counting it against a short budget.
        // HandOffBudgetFrames / HandOffBudgetSeconds only stop a run whose readback never arrives.
        const int CheckFrames = 10, HandOffBudgetFrames = 240;
        const float HandOffBudgetSeconds = 20f;
        static LiberaFxEffect effect;
        static string swarmId, copyId, echoId;
        static int startFrame, firstHandOffFrame = -1;
        static float startTime;
        static double startRealtime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-point-set-source-verification.txt");

        static LiberaGpuPointSetSourceVerification() => EditorApplication.playModeStateChanged += Changed;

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
                // "Swarm <id>", "Copy <id>", "Echo <id>".
                var nodes = File.ReadAllLines(Path.Combine(directory, "gpu-point-set-source.nodes.txt"))
                    .Select(line => line.Trim().Split(' ')).Where(parts => parts.Length == 2)
                    .ToDictionary(parts => parts[0], parts => parts[1]);
                swarmId = nodes["Swarm"];
                copyId = nodes["Copy"];
                echoId = nodes["Echo"];
                var camera = new GameObject("Point Set source camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[]
                {
                    new LiberaFxUnityGpuProgramBinding { nodeId = swarmId, spawnRate = 0, sizeScale = 1 },
                    new LiberaFxUnityGpuProgramBinding { nodeId = copyId, spawnRate = 0, sizeScale = 1 }
                });
                var bytes = File.ReadAllBytes(Path.Combine(directory, "gpu-point-set-source.lfxp"));
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("GPU Point Set source");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                Time.captureFramerate = 60; // game time by frames: batchmode frames are far shorter than 1/60 s
                startFrame = Time.frameCount;
                startTime = Time.time;
                startRealtime = EditorApplication.timeSinceStartup;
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
                var swarm = GpuSystem(swarmId);
                Require(swarm.PointSetPublishCount == 2, "Swarm publishes two Point Sets: " + swarm.PointSetPublishCount);
                var points = Publish(swarm, false);
                if (firstHandOffFrame < 0 && points.HandOffs > 0) firstHandOffFrame = Time.frameCount - startFrame;
                // Wait in frames and game time, then until the readback has been handed over
                // at least twice (it keeps flowing, not a one-off), within a budget that only catches a readback that
                // never arrives.
                var frames = Time.frameCount - startFrame;
                var waited = EditorApplication.timeSinceStartup - startRealtime;
                var outOfBudget = frames >= HandOffBudgetFrames && waited >= HandOffBudgetSeconds;
                if (!outOfBudget && (frames < CheckFrames || Time.time < startTime + 0.5f || points.HandOffs < 2)) return;
                EditorApplication.update -= Check;
                var report = Verify(swarm, points, Publish(swarm, true));
                Require(LiberaGpuWork.LateLoads == "", "These shaders loaded in a step, not when the effect was made:" + LiberaGpuWork.LateLoads);
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU Point Set sources match Core's reference\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static LiberaGpuPointSetPublish Publish(LiberaGpuParticleRuntime swarm, bool topology)
        {
            for (var index = 0; index < swarm.PointSetPublishCount; ++index)
                if (swarm.PointSetPublish(index).Payload.IsTopology == topology) return swarm.PointSetPublish(index);
            throw new InvalidOperationException("Swarm publishes no " + (topology ? "Topology" : "Particle") + " Points.");
        }

        static string Verify(LiberaGpuParticleRuntime swarm, LiberaGpuPointSetPublish points, LiberaGpuPointSetPublish lines)
        {
            // Snapshot now, so the region and the buffers it was made from are read at the same moment (the particles age).
            swarm.SnapshotPointSets();
            var particles = new LiberaGpuParticle[swarm.Capacity];
            swarm.ReadbackForDiagnostics(particles);
            var pointsRegion = Read(points);
            Require(NativeInstance.ReferencePointSetParticles(particles, points.Payload.points, out var pointsReference) == NativeResult.Ok,
                "Core's particle reference.");
            var report = Compare("Swarm Points", pointsRegion, pointsReference, points.Payload);
            Require(pointsRegion[0] == 16, "Swarm Points holds the 16 live particles: " + pointsRegion[0]);

            var chain = swarm.Topology((int)lines.Payload.topology);
            Require(chain.PublishOnly, "Swarm Chain is a publish-only topology.");
            Require(chain.ReadBuffersForTest(out var topologyPoints, out var segments, out var counters), "Swarm Chain was built.");
            var slots = (int)lines.Payload.slots;
            var segmentCount = Math.Min(counters[1], (uint)slots);
            Require(NativeInstance.ReferencePointSetTopology(topologyPoints.Take(slots * 12).ToArray(), counters[0],
                segments.Take(slots).ToArray(), segmentCount, lines.Payload.points, lines.Payload.primitives, out var linesReference) == NativeResult.Ok,
                "Core's topology reference.");
            var linesRegion = Read(lines);
            report += Compare("Swarm Lines", linesRegion, linesReference, lines.Payload);
            Require(linesRegion[0] == 16 && linesRegion[1] == 15, $"Swarm Lines is one strip of 16 points and 15 lines: {linesRegion[0]}, {linesRegion[1]}");

            // GPU Copy: particle i at Swarm point i + (0, 0, 1) (installed into Copy's World Field data before it stepped).
            var copy = GpuSystem(copyId);
            var copied = new LiberaGpuParticle[copy.Capacity];
            copy.ReadbackForDiagnostics(copied);
            var live = particles.Where(p => p.Alive).ToArray();
            var followed = 0;
            var worst = 0f;
            for (var index = 0; index < Math.Min(copied.Length, live.Length); ++index)
            {
                if (!copied[index].Alive) continue;
                var expected = live[index].Position + new Vector3(0, 0, 1);
                var error = (copied[index].Position - expected).magnitude;
                worst = Math.Max(worst, error);
                if (error < 1e-5f) ++followed;
            }
            report += $"Copy: {followed} of {copied.Count(p => p.Alive)} live particles at Swarm point + (0, 0, 1), worst {worst:G3}\n";
            Require(followed == 16, "Copy particle i follows Swarm point i + (0, 0, 1): " + report);

            // The readback: only Swarm Points (Echo reads it on the CPU) is handed to the host, repeatedly. Its latency in
            // frames is reported, not bounded (#228): it depends on how busy the GPU and the machine are.
            report += $"readback: Swarm Points {points.ReadbackRequests} requests, {points.HandOffs} hand-offs (first at frame {firstHandOffFrame}, last {points.LastHandOff}); " +
                $"Swarm Lines {lines.ReadbackRequests} requests, {lines.HandOffs} hand-offs\n";
            Require(points.HandOffs >= 2 && points.LastHandOff == NativeResult.Ok && firstHandOffFrame >= 0,
                "Swarm Points is read back and handed to the host, more than once: " + report);
            Require(lines.ReadbackRequests == 0 && lines.HandOffs == 0, "Swarm Lines has no CPU reader and is never read back: " + report);
            Require(effect.InspectCpuParticleCount(new NativeSignal(echoId).Id, out var echoes) == NativeResult.Ok, "Read Echo's particle count.");
            report += $"Echo: {echoes} CPU particles\n";
            return report;
        }

        static uint[] Read(LiberaGpuPointSetPublish publish)
        {
            var words = new uint[publish.Payload.regionWords];
            publish.Region.GetData(words);
            return words;
        }

        // Word for word: integer words (header counts and capacities, line corners) exactly, float words within 1e-5.
        static string Compare(string name, uint[] gpu, uint[] reference, LiberaGpuPointSetPublishPayload payload)
        {
            Require(gpu.Length == reference.Length, $"{name}: region sizes {gpu.Length} and {reference.Length}.");
            var corners = 8 + 18 * payload.points;
            var table = corners + 3 * payload.primitives;
            var different = 0;
            var first = -1;
            var worst = 0f;
            for (var index = 0; index < gpu.Length; ++index)
            {
                if (gpu[index] == reference[index]) continue;
                var integer = index < 8 && index != 2 || index >= corners && index < table;
                var a = BitConverter.Int32BitsToSingle((int)gpu[index]);
                var b = BitConverter.Int32BitsToSingle((int)reference[index]);
                var error = Math.Abs(a - b);
                if (!integer && error <= 1e-5f * Math.Max(1f, Math.Abs(b)))
                {
                    worst = Math.Max(worst, error);
                    continue;
                }
                ++different;
                if (first < 0) first = index;
            }
            var report = $"{name}: {gpu.Length} words, {gpu[0]} points, {gpu[1]} primitives, {different} differ, worst float error {worst:G3}\n";
            Require(different == 0, $"{name} matches Core's reference word for word (first difference at word {first}: " +
                (first >= 0 ? $"{gpu[first]:X8} vs {reference[first]:X8}" : "") + "): " + report);
            return report;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
