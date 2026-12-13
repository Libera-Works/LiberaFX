using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Topology backend (#88, docs/design/topology-backend.md): each CPU particle topology fixture plays twice, with
    /// Parent (the CPU) and ComputeOnly (LiberaGpuTopology.compute, read back), and the Ribbon renderers' vertices must
    /// match every frame. Same as Unreal's Libera.Runtime.TopologyCompute and Godot's topology_compute_smoke.
    /// Fixtures: dotnet run --project Tests -- --topology-fixtures DIR; set LIBERAFX_UNITY_TOPOLOGY_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaTopologyComputeVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaTopologyComputeVerification
    {
        const string Key = "LiberaTopologyComputeVerification.Active";
        static readonly string[] Names = { "trail", "chain", "spatial", "shortest-path", "propagation", "sequential", "merged", "chain-placed" };
        static LiberaFxSpawnableComponent[,] effects;
        static int startFrame, compared;
        static long[] most;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "topology-compute-verification.txt");

        static LiberaTopologyComputeVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Require(SystemInfo.supportsComputeShaders, "This device has no compute shaders.");
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_TOPOLOGY_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_TOPOLOGY_FIXTURES.");
                var camera = new GameObject("Topology camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var material = new Material(Shader.Find("Hidden/LiberaFx/Verification/VertexColor"));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "renderAssets", new[]
                {
                    Ribbon("/Game/T_Ribbon", material),
                    Ribbon("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", material)
                });
                effects = new LiberaFxSpawnableComponent[Names.Length, 2];
                most = new long[Names.Length];
                for (var i = 0; i < Names.Length; ++i)
                {
                    var bytes = File.ReadAllBytes(Path.Combine(directory, Names[i] + ".lfxp"));
                    for (var backend = 0; backend < 2; ++backend)
                    {
                        var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                        asset.SetPackageBytes(bytes);
                        var owner = new GameObject(Names[i] + (backend == 0 ? " Parent" : " ComputeOnly"));
                        owner.SetActive(false);
                        var effect = owner.AddComponent<LiberaFxSpawnableComponent>();
                        Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + Names[i] + ": " + effect.LastError);
                        effect.TopologyBackend = backend == 0 ? LiberaFxTopologyBackendChoice.Parent : LiberaFxTopologyBackendChoice.ComputeOnly;
                        owner.SetActive(true);
                        Require(effect.Play() == NativeResult.Ok, "Play " + Names[i] + ": " + effect.LastError);
                        Require(effect.TopologyBackendInUse == (backend == 0 ? LiberaFxTopologyBackend.Parent : LiberaFxTopologyBackend.ComputeOnly),
                            Names[i] + ": the host's backend");
                        effects[i, backend] = effect;
                    }
                }
                // Fixed 1/60 s frames, as Unreal and Godot step: batchmode frame times vary between runs, and a distance
                // within float rounding of another (design note, "Precision") could then pick another neighbour.
                Time.captureDeltaTime = 1f / 60;
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            try
            {
                var cpu = new List<float>();
                var gpu = new List<float>();
                for (var i = 0; i < Names.Length; ++i)
                {
                    var parent = effects[i, 0].TopologyRibbons(cpu);
                    var compute = effects[i, 1].TopologyRibbons(gpu);
                    Require(string.IsNullOrEmpty(effects[i, 1].LastError), Names[i] + " has no error: " + effects[i, 1].LastError);
                    Require(parent.computeUpdates == 0, Names[i] + ": Parent ran on compute");
                    Require(compute.cpuUpdates == 0 && compute.fallback == 0,
                        $"{Names[i]}: ComputeOnly ran {compute.cpuUpdates} updates on the CPU ({NativeTopologyCompute.FallbackName(compute.fallback)})");
                    Require(effects[i, 0].ElapsedTime == effects[i, 1].ElapsedTime, Names[i] + ": the pair advanced together");
                    Require(cpu.Count == gpu.Count, $"{Names[i]} frame {Time.frameCount - startFrame}: {cpu.Count} CPU floats, {gpu.Count} compute");
                    for (var k = 0; k < cpu.Count; ++k)
                        Require(Math.Abs(cpu[k] - gpu[k]) <= 1e-3f * Math.Max(1f, Math.Abs(cpu[k])),
                            $"{Names[i]} frame {Time.frameCount - startFrame} float {k}: CPU {cpu[k]} compute {gpu[k]}");
                    most[i] = Math.Max(most[i], cpu.Count);
                }
                ++compared;
                if (Time.frameCount < startFrame + 120 || effects[0, 0].ElapsedTime < 2.0) return;
                EditorApplication.update -= Check;
                var report = "";
                for (var i = 0; i < Names.Length; ++i)
                {
                    var status = effects[i, 1].TopologyRibbons(null);
                    report += $"{Names[i]}: vertexFloats={most[i]} computeUpdates={status.computeUpdates} cpuUpdates={status.cpuUpdates}\n";
                    Require(most[i] > 0, Names[i] + " draws a ribbon: " + report);
                    Require(status.computeUpdates > 0, Names[i] + " ran on compute: " + report);
                }
                File.WriteAllText(ResultPath, report + $"PASS: ComputeOnly topologies draw what Parent draws ({compared} frames compared)\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static LiberaFxUnityRenderAssetBinding Ribbon(string identity, Material material) =>
            new LiberaFxUnityRenderAssetBinding { assetIdentity = identity, texture = Texture2D.whiteTexture, defaultMaterials = new[] { material } };

        static void Set(object target, string name, object value) =>
            target.GetType().GetField(name, BindingFlags.NonPublic | BindingFlags.Instance).SetValue(target, value);
        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => EditorApplication.Exit(error == null ? 0 : 1);
        }
    }
}
