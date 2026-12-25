using System;
using System.IO;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// CPU Topology ribbons in Unity (#82 W8-2): Ribbon renderer of particles (W3-2) and of what a Field captured (W4).
    /// The CPU fountain alone, with a Trail and with a Chain; the FieldTethers sample with and without its tethers.
    /// Particles are identical (same seed), so the ribbon is the difference in uploaded vertices. Same expectations
    /// as Unreal's Libera.Runtime.TopologyRibbon and FieldTethers.
    /// Fixtures: dotnet run --project Tests -- --topology-fixtures DIR; set LIBERAFX_UNITY_TOPOLOGY_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaTopologyRibbonVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaTopologyRibbonVerification
    {
        const string Key = "LiberaTopologyRibbonVerification.Active";
        // 5.. topology-ops-restore T1: the restored rules and a Merge (Spatial + Chain, filtered).
        static readonly string[] Names = { "plain", "trail", "chain", "field-tethers-plain", "field-tethers",
            "spatial", "shortest-path", "propagation", "sequential", "merged",
            // #92: the Chain of a fountain drawn by a Direct Draw at its own Draw Matrix (#286: one per point).
            "chain-placed",
            // #103: a Point Set topology (sphere points joined by Spatial), without and with its Ribbon renderer.
            "point-set-topology-plain", "point-set-topology",
            // #183: a Point Set joined by Point Order (closed) and drawn by four Direct Ribbons, no particles.
            "point-set-rings", "surface" };
        static LiberaFxEffect[] effects;
        static int startFrame;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "topology-ribbon-verification.txt");

        static LiberaTopologyRibbonVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var camera = new GameObject("Topology camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var material = new Material(Shader.Find("Hidden/LiberaFx/Verification/VertexColor"));
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                Set(bindings, "renderAssets", new[]
                {
                    Ribbon("/Engine/EngineResources/WhiteSquareTexture.WhiteSquareTexture", material)
                });
                effects = new LiberaFxEffect[Names.Length];
                for (var i = 0; i < Names.Length; ++i)
                {
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, Names[i] + ".lfxp")));
                    var owner = new GameObject(Names[i]);
                    owner.SetActive(false);
                    effects[i] = owner.AddComponent<LiberaFxEffect>();
                    Require(effects[i].ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + Names[i] + ": " + effects[i].LastError);
                    owner.SetActive(true);
                    Require(effects[i].Play() == NativeResult.Ok, "Play " + Names[i] + ": " + effects[i].LastError);
                }
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            // Effect time as on Unreal and Godot (120 steps of 1/60 s); batchmode frames can be short.
            if (Time.frameCount < startFrame + 120 || Array.Exists(effects, effect => effect.EffectTime < 2.5)) return;
            EditorApplication.update -= Check;
            try
            {
                var uploaded = new long[Names.Length];
                var report = "";
                for (var i = 0; i < Names.Length; ++i)
                {
                    Require(string.IsNullOrEmpty(effects[i].LastError), Names[i] + " has no error: " + effects[i].LastError);
                    uploaded[i] = effects[i].RenderStatistics.uploadedVertices;
                    report += $"{Names[i]}: t={effects[i].EffectTime:F2} uploadedVertices={uploaded[i]} uploads={effects[i].RenderStatistics.geometryUploads}\n";
                }
                Require(uploaded[0] > 0 && uploaded[3] > 0, "The particles draw: " + report);
                Require(uploaded[1] > uploaded[0], "The Trail ribbon draws geometry: " + report);
                Require(uploaded[2] > uploaded[0], "The Chain ribbon draws geometry: " + report);
                Require(uploaded[4] > uploaded[3], "The FieldTethers tethers draw what the core swallowed: " + report);
                for (var i = 5; i < 11; ++i)
                    Require(uploaded[i] > uploaded[0], $"The {Names[i]} ribbon draws geometry: " + report);
                Require(uploaded[9] > uploaded[2] && uploaded[9] > uploaded[5], "The Merge draws both branches: " + report);
                Require(uploaded[10] == uploaded[2], "Placement moves the Chain, not its shape: " + report);
                Require(uploaded[12] > uploaded[11], "The Point Set topology draws geometry: " + report);
                // #479: a Point Set and particles joined along the edges of a ball.
                Require(uploaded[14] > 0, "Surface Edges draw the lines of a ball: " + report);
                Require(uploaded[13] > 0, "The Point Set rings draw without a particle system: " + report);
                // #194: Direct Draws only at the root, End automatically when idle on: the effect has no end of its own.
                Require(effects[13].State != LiberaFxEffectState.Finished, "The Point Set rings are still playing (a Direct Draw-only effect stays until stopped): " + report);
                File.WriteAllText(ResultPath, report + "PASS: Unity draws particle and Field topologies with Ribbon renderer\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static LiberaFxUnityRenderAssetBinding Ribbon(string identity, Material material) =>
            new LiberaFxUnityRenderAssetBinding { assetIdentity = identity, texture = Texture2D.whiteTexture, defaultMaterials = new[] { material } };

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
