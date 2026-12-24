using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #455 (docs/design/fluid-fields.md): GPU particles read a fluid by a copy on the GPU. Each fixture has a Fluid 2D and two
    /// systems of GPU particles, "Near" of the fluid's own effect and "Far" of an effect placed in it; each stands at (3, 0, 0) + the
    /// velocity that it reads, and a CPU particle at the origin sees how far away that is. In "gpu-only" nothing on the CPU reads the
    /// fluid, so no grid may come back; in "with-cpu" the particle Leaf reads the same place on the CPU; in "pushed"
    /// the fluid has no flow of its own, a Fluid 3D pushes it; in "flow-map" each effect has a Flow Map Field
    /// instead, and the particles stand at (3, 3, 0) + the first texel of its texture. Each plays twice at once,
    /// upright and, 100 m away, turned. Same expectations as Unreal's Libera.Runtime.GpuFluid.
    /// Fixtures: CommentImageSmokeTests --world-field-fixtures DIR (gpu-fluid.txt); set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaGpuFluidVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaGpuFluidVerification
    {
        const string Key = "LiberaGpuFluidVerification.Active";
        const double LimitSeconds = 60; // only stops a run whose readback never lands
        static readonly LiberaFxEffect[] effects = new LiberaFxEffect[2];
        static string directory, report = "";
        static string[][] fixtures;
        static int round;
        static float startTime;
        static double startRealtime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "gpu-fluid-verification.txt");

        static LiberaGpuFluidVerification() => EditorApplication.playModeStateChanged += Changed;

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
                Time.captureDeltaTime = 1f / 60f;
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_WORLD_FIELD_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_WORLD_FIELD_FIXTURES.");
                fixtures = File.ReadAllLines(Path.Combine(directory, "gpu-fluid.txt"))
                    .Select(line => line.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries)).ToArray();
                Require(fixtures.Length == 5 && fixtures.All(parts => parts.Length >= 6), "gpu-fluid.txt names five fixtures.");
                var camera = new GameObject("GPU Fluid camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 0, -10);
                camera.tag = "MainCamera";
                Play();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Play()
        {
            var parts = fixtures[round];
            for (var index = 0; index < 2; ++index)
            {
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                bindings.GetType().GetField("gpuPrograms", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings,
                    parts.Skip(4).Take(2).Select(id => new LiberaFxUnityGpuProgramBinding { nodeId = id, spawnRate = 1, sizeScale = 1 }).ToArray());
                if (parts[0] == "flow-map")
                {
                    // Rows of a Unity texture go from the bottom to the top; the first texel of the picture is in the last one.
                    var texture = new Texture2D(2, 2, TextureFormat.RGBAFloat, false, true);
                    texture.SetPixels(new[] { new Color(.75f, .875f, 0), new Color(.25f, .875f, 0), new Color(.75f, .125f, 0), new Color(.25f, .125f, 0) });
                    texture.Apply(false);
                    bindings.GetType().GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance).SetValue(bindings, new[]
                        { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Game/FX/T_FlowMapFixture.T_FlowMapFixture", texture = texture } });
                }
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, parts[1])));
                var owner = new GameObject(parts[0] + (index == 0 ? " upright" : " turned"));
                // Turned about an axis that is none of the fluid's: the particles see the same, if the velocity turns too.
                if (index == 1) owner.transform.SetPositionAndRotation(new Vector3(100, 0, 0), Quaternion.AngleAxis(63, new Vector3(1, 2, 3).normalized));
                owner.SetActive(false);
                effects[index] = owner.AddComponent<LiberaFxEffect>();
                Require(effects[index].ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + owner.name + ": " + effects[index].LastError);
                owner.SetActive(true);
                Require(effects[index].Play() == NativeResult.Ok, "Play " + owner.name + ": " + effects[index].LastError);
                Require(effects[index].SynchronizeOwnerTransform() == NativeResult.Ok, "Owner Matrix " + owner.name + ": " + effects[index].LastError);
            }
            startTime = Time.time;
            startRealtime = EditorApplication.timeSinceStartup;
        }

        static void Check()
        {
            try
            {
                foreach (var effect in effects)
                    Require(string.IsNullOrEmpty(effect.LastError), effect.name + " has no error: " + effect.LastError);
                if (Time.time - startTime < 2.5f) return;
                var parts = fixtures[round];
                var read = new List<(NativeCpuParticleSnapshot Near, NativeCpuParticleSnapshot Far, NativeCpuParticleSnapshot Leaf, LiberaFluidFieldReadback Field)>();
                foreach (var effect in effects)
                {
                    var fields = effect.RootFluidsForDiagnostics.Select(fluid => fluid.FluidField)
                        .Concat(effect.RootVolumesForDiagnostics.Select(volume => volume.FluidField)).Where(field => field != null).ToArray();
                    Require(fields.Length == (parts[0] == "pushed" ? 2 : 1) && fields.All(field => field.GridsMade > 0), effect.name + ": the fluid makes its grid on the GPU.");
                    var alive = Read(effect, parts[2], out var near) & Read(effect, parts[3], out var far);
                    var leaf = default(NativeCpuParticleSnapshot);
                    if (parts.Length > 6) alive &= Read(effect, parts[6], out leaf) && fields[0].Deliveries > 0;
                    // The particles come back from the GPU a few frames late, however many a busy machine plays meanwhile.
                    if (!alive || near.ColorA != 1 || far.ColorA != 1)
                    {
                        Require(EditorApplication.timeSinceStartup - startRealtime < LimitSeconds,
                            $"{effect.name}: both systems are seen: {near.ColorA}, {far.ColorA}, {fields[0].Deliveries} grids read back.");
                        return;
                    }
                    read.Add((near, far, leaf, fields[0]));
                }
                var line = $"{parts[0]}: upright {read[0].Near.ColorB:F4} {read[0].Far.ColorB:F4}, turned {read[1].Near.ColorB:F4} {read[1].Far.ColorB:F4}, " +
                    $"{read[0].Field.Deliveries} and {read[1].Field.Deliveries} grids read back\n";
                var seen = read[0].Near.ColorB;
                // A Flow Map lies in the space of the effect and does not follow the owner: only the upright one is asked.
                var map = parts[0] == "flow-map";
                var problem = map ? Math.Abs(seen - Math.Sqrt(3.5 * 3.5 + 2.25 * 2.25)) < .02 ? null : "The particles read the first texel of the Flow Map: "
                    : Math.Abs(seen - 3) > .05 ? null : "The GPU particles read a flow: ";
                if (map && Math.Abs(read[0].Far.ColorB - seen) >= .02) problem ??= "The placed effect reads its own Flow Map: ";
                if (!map) foreach (var other in new[] { read[0].Far.ColorB, read[1].Near.ColorB, read[1].Far.ColorB })
                    if (Math.Abs(other - seen) >= .02) problem ??= "The reader of the other effect and the turned fluid agree: ";
                if (parts.Length > 6)
                {
                    var flow = read[0].Leaf;
                    var expected = Math.Sqrt((3 + flow.ColorR) * (3 + flow.ColorR) + flow.ColorG * flow.ColorG + flow.ColorB * flow.ColorB);
                    if (Math.Abs(seen - expected) >= .02) problem ??= $"GPU and CPU read the same flow ({expected:F4}): ";
                }
                // On a busy machine what comes back is from the start, when the flow still grows: look again until the time is up.
                if (problem != null && EditorApplication.timeSinceStartup - startRealtime < LimitSeconds) return;
                report += line;
                Require(problem == null, problem + report);
                if (parts.Length <= 6) Require(read.All(item => item.Field.Deliveries == 0), "Nothing is read back when only the GPU reads: " + report);
                foreach (var effect in effects)
                {
                    effect.Stop();
                    UnityEngine.Object.Destroy(effect.gameObject);
                }
                if (++round < fixtures.Length)
                {
                    Play();
                    return;
                }
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU particles read a fluid without the CPU\n");
                Finish(null);
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static bool Read(LiberaFxEffect effect, string system, out NativeCpuParticleSnapshot particle)
        {
            particle = default;
            var id = new NativeSignal(system).Id;
            return effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok && count > 0 &&
                effect.InspectCpuParticle(id, 0, out particle) == NativeResult.Ok;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureDeltaTime = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
