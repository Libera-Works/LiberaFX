using System;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// GPU particles as Topology sources in Unity (#82 W8-4): curl particles with a Trail, a Chain and a Radial
    /// that the GPU builds from its particle buffer. The test reads the counters back (playback never reads)
    /// and checks the built points: the strips have points and segments, the draw arguments cover them,
    /// positions are finite and u runs 0..1 along a strip. Same expectations as Unreal's Libera.Runtime.GpuTopology.
    /// Fixtures: dotnet run --project Tests -- --topology-fixtures DIR; set LIBERAFX_UNITY_TOPOLOGY_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuTopologyVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuTopologyVerification
    {
        const string Key = "LiberaGpuTopologyVerification.Active";
        static string[] names;
        static LiberaFxEffect[] effects;
        static int startFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-topology-verification.txt");

        static LiberaGpuTopologyVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_TOPOLOGY_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_TOPOLOGY_FIXTURES.");
                var lines = File.ReadAllLines(Path.Combine(directory, "gpu-topology.txt")).Select(line => line.Split(' ')).ToArray();
                Require(lines.Length == 15, "Fifteen GPU topology fixtures (Trail, Chain, Radial, the restored rules, two Custom Topologies, the looped, the placed and the interpolated Chain, a surface).");
                var camera = new GameObject("GPU topology camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                names = lines.Select(parts => parts[0]).ToArray();
                effects = new LiberaFxEffect[lines.Length];
                for (var i = 0; i < lines.Length; ++i)
                {
                    var bytes = File.ReadAllBytes(Path.Combine(directory, names[i] + ".lfxp"));
                    var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                    Set(bindings, "gpuPrograms", new[] { new LiberaFxUnityGpuProgramBinding { nodeId = lines[i][1],
                        spawnRate = 1, sizeScale = 1 } });
                    Set(bindings, "renderAssets", Array.Empty<LiberaFxUnityRenderAssetBinding>());
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(bytes);
                    var owner = new GameObject(names[i]);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxEffect>();
                    Require(effects[i].ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + names[i] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + names[i] + ": " + effects[i].LastError);
                }
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.frameCount < startFrame + 30 || Array.Exists(effects, effect => effect.EffectTime < 0.5)) return;
            EditorApplication.update -= Check;
            try
            {
                var report = "";
                // #92: mean built point (effect world) per fixture: gpu-chain-placed is gpu-chain drawn by a Direct
                // Draw at (1000, 0, 500); the system's own Draw Matrix does not apply to it (#286).
                var means = new Vector3[effects.Length];
                for (var i = 0; i < effects.Length; ++i)
                {
                    Require(string.IsNullOrEmpty(effects[i].LastError), names[i] + " has no error: " + effects[i].LastError);
                    var gpu = effects[i].GetComponentsInChildren<LiberaGpuParticleRuntime>();
                    Require(gpu.Length == 1 && gpu[0].TopologyCount == 1, names[i] + " has one GPU topology.");
                    Require(gpu[0].ReadTopologyForTest(0, 64, out var counters, out var points), names[i] + " topology readback.");
                    uint built = counters[0], segments = counters[1], vertices = counters[4];
                    report += $"{names[i]}: points={built} segments={segments} vertices={vertices} instances={counters[5]}\n";
                    Require(built >= 2, names[i] + " builds points: " + report);
                    Require(segments >= 1 && segments < built, names[i] + " builds segments: " + report);
                    Require(vertices == segments * 6, names[i] + " draws six vertices per segment: " + report);
                    Require(counters[5] == 1, names[i] + " draws one instance: " + report);
                    var spares = 0;
                    for (var p = 0; p < points.Length / 3; ++p)
                    {
                        var position = points[p * 3];
                        var along = points[p * 3 + 2];
                        Require(float.IsFinite(position.x) && float.IsFinite(position.y) && float.IsFinite(position.z) && position.w >= 0,
                            names[i] + " points are finite with nonnegative widths (point " + p + " of " + built + ": position " +
                            position.ToString("R") + ", along " + along.ToString("R") + "; " + report.TrimEnd() + ").");
                        Require(along.x >= -1e-4f, names[i] + " u runs along the strips (point " + p + ": along " + along.ToString("R") + ").");
                        // #301: lane y is the spare side direction, packed as a float in [2, 4), or 0 (no turn).
                        Require(along.y == 0 || (along.y >= 2 && along.y < 4), names[i] + " keeps a spare side direction or none (point " + p +
                            ": along " + along.ToString("R") + ").");
                        if (along.y != 0) ++spares;
                    }
                    Require(names[i] != "gpu-chain" || spares > 0, "gpu-chain stores spare side directions.");
                    var shown = (int)Math.Min(built, (uint)(points.Length / 3));
                    if (names[i] == "gpu-chain-loop") report += CheckLoop(points, shown, names[i]);
                    Require(names[i] != "gpu-seams" || (segments == 18 && built == 36),
                        "gpu-seams joins 8 particles along the 18 lines of a box: " + report);
                    Require(names[i] != "gpu-surface" || (segments == 120 && built == 240),
                        "gpu-surface joins 42 particles along the 120 edges of a ball: " + report);
                    if (names[i] == "gpu-interpolated") report += CheckInterpolated(points, shown, segments, names[i]);
                    for (var p = 0; p < shown; ++p) means[i] += (Vector3)points[p * 3] / Math.Max(shown, 1);
                }
                var chain = Array.IndexOf(names, "gpu-chain");
                var placed = Array.IndexOf(names, "gpu-chain-placed");
                if (chain >= 0 && placed >= 0)
                {
                    var offset = means[placed] - means[chain];
                    report += $"gpu-chain-placed - gpu-chain mean point: {offset}\n";
                    Require(Math.Abs(offset.x - 1000) < 100 && Math.Abs(offset.y) < 100 && Math.Abs(offset.z - 500) < 100,
                        "The placed GPU Chain is built in effect world (system Draw Matrix x Ribbon renderer Matrix): " + report);
                }
                Require(LiberaGpuWork.LateLoads == "", "These shaders loaded in a step, not when the effect was made:" + LiberaGpuWork.LateLoads);
                File.WriteAllText(ResultPath, report + "PASS: Unity builds every GPU topology rule like Unreal\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        // #409: Interpolate (Linear, 8 pieces): seven points between two particles, on the straight line between them. Same
        // check as Unreal and Godot.
        static string CheckInterpolated(Vector4[] points, int shown, uint segments, string name)
        {
            const int pieces = 8;
            Require(segments % pieces == 0, $"{name} divides every link into {pieces} ({segments} segments).");
            var added = 0;
            for (var p = 0; p < shown; ++p)
            {
                var first = (int)((uint)BitConverter.SingleToInt32Bits(points[p * 3 + 2].z) & 0x7fffffffu);
                var step = (p - first) % pieces;
                var from = p - step;
                if (step == 0 || from + pieces >= shown) continue;
                Vector3 a = points[from * 3], b = points[(from + pieces) * 3], here = points[p * 3];
                var expected = Vector3.LerpUnclamped(a, b, step / (float)pieces);
                Require((here - expected).magnitude <= 1e-3f + 1e-4f * (b - a).magnitude,
                    $"{name} point {p} lies on its link ({here.ToString("R")} for {expected.ToString("R")}).");
                if ((b - a).magnitude > 1e-3f) ++added;
            }
            Require(added >= pieces - 1, name + " puts points between the particles.");
            return $"{name}: added points checked {added}\n";
        }

        // #186: the Loop closes every strip of three or more points: bit 31 on its first index marks it, and its last point
        // is the seam, the first point again with U at the loop length (1, Stretch). Same check as Unreal and Godot.
        static string CheckLoop(Vector4[] points, int shown, string name)
        {
            var closed = 0;
            for (var p = 0; p < shown; ++p)
            {
                var firstBits = (uint)BitConverter.SingleToInt32Bits(points[p * 3 + 2].z);
                var last = (uint)BitConverter.SingleToInt32Bits(points[p * 3 + 2].w);
                if ((firstBits & 0x7fffffffu) != p || (firstBits & 0x80000000u) == 0 || last >= shown) continue;
                ++closed;
                Require(points[last * 3] == points[p * 3] && Math.Abs(points[last * 3 + 2].x - 1) < 1e-4f,
                    $"{name} closes strip {p} at its seam {last} (u {points[last * 3 + 2].x}).");
            }
            Require(closed >= 1, name + " closes its strips.");
            return $"{name}: closed strips seen {closed}\n";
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
