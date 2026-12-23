using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Emit from Shape (#192, docs/design/shape-attribute.md), same fixtures and limits as Godot's emit_from_shape_smoke and
    /// Unreal's Libera.Runtime.EmitFromShape: particles on a sphere of radius 1 of the Attribute Graph, from its surface (its
    /// Point Set), from its inside (the formula) and, for a twisted sphere ("solid"), from the inside by a Point Set with
    /// weights by volume; "text" is the points of a text (#116). emit-shape-*.lfxp: CPU particles, 100 in the first step; gpu-emit-shape-*.lfxp: 64 GPU particles (text: 256).
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaEmitFromShapeVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaEmitFromShapeVerification
    {
        const string Key = "LiberaEmitFromShapeVerification.Active";
        static readonly string[] Shapes = { "surface", "inside", "solid", "text" };
        static string directory;
        static int stage; // two for each shape: CPU, then GPU
        static float stageStart;
        static LiberaFxEffect effect;
        static string report = "";
        static bool Gpu => stage % 2 == 1;
        static string Name => (Gpu ? "gpu-emit-shape-" : "emit-shape-") + Shapes[stage / 2];
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "emit-from-shape-verification.txt");

        static LiberaEmitFromShapeVerification() => EditorApplication.playModeStateChanged += Changed;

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
                directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_POINT_SET_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_POINT_SET_FIXTURES.");
                Time.captureFramerate = 60; // the CPU particles are read where the first step made them
                var camera = new GameObject("Emit from Shape camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                Begin();
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Begin()
        {
            var bytes = File.ReadAllBytes(Path.Combine(directory, Name + ".lfxp"));
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            if (Gpu)
            {
                bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)
                    .SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = NodeId(), spawnRate = 1, sizeScale = 1 } });
            }
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var owner = new GameObject(Name);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure " + Name + ": " + effect.LastError);
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, "Play " + Name + ": " + effect.LastError);
            stageStart = Time.time;
        }

        static string NodeId() => File.ReadAllText(Path.Combine(directory, Name + ".node.txt")).Trim();

        static void Check()
        {
            try
            {
                var elapsed = Time.time - stageStart;
                Vector3[] places;
                if (Gpu)
                {
                    if (elapsed < 10f / 60) return;
                    places = ReadGpu();
                }
                else
                {
                    places = ReadCpu();
                    if (places.Length == 0 && elapsed < 1) return;
                }
                CheckPlaces(places);
                UnityEngine.Object.Destroy(effect.gameObject);
                if (++stage < Shapes.Length * 2) { Begin(); return; }
                EditorApplication.update -= Check;
                File.WriteAllText(ResultPath, report + "PASS: Emit from Shape on CPU and GPU particles\n");
                Finish(null);
            }
            catch (Exception error)
            {
                EditorApplication.update -= Check;
                Finish(error);
            }
        }

        static Vector3[] ReadCpu()
        {
            var system = new NativeSignal(NodeId()).Id;
            Require(effect.InspectCpuParticleCount(system, out var count) == NativeResult.Ok, "Count " + Name + ": " + effect.LastError);
            var places = new Vector3[count];
            for (var index = 0u; index < count; ++index)
            {
                Require(effect.InspectCpuParticle(system, index, out var particle) == NativeResult.Ok, "Read particle " + index);
                places[index] = new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ);
            }
            return places;
        }

        static Vector3[] ReadGpu()
        {
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, Name + ": the effect runs one GPU Particle.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            return particles.Where(particle => particle.Alive).Select(particle => particle.Position).ToArray();
        }

        // A place on the surface has the radius of the sphere (its flat faces lie a little inside); the inside is filled
        // evenly, so about a third of the places are nearer to the middle than 0.7.
        static void CheckPlaces(Vector3[] places)
        {
            var radii = places.Select(place => place.magnitude).DefaultIfEmpty(0).ToArray();
            var inner = places.Count(place => place.magnitude < 0.7f);
            var middle = places.Aggregate(Vector3.zero, (sum, place) => sum + place) / Mathf.Max(1, places.Length);
            var line = $"{Name}: {places.Length} particles, radius {radii.Min()} .. {radii.Max()}, inner {inner}, middle {middle}";
            report += line + "\n";
            Debug.Log(line);
            Require(places.Length >= 64, "Enough particles: " + line);
            Require(radii.Max() < (Shapes[stage / 2] == "text" ? 1.05f : 1.01f), "Every particle is in the sphere: " + line);
            Require(middle.magnitude < 0.35f, "The particles are all around: " + line);
            if (Shapes[stage / 2] == "text") // #116: the points of a text are flat, upright and as wide as the word
            {
                var low = places.Aggregate(Vector3.Min);
                var high = places.Aggregate(Vector3.Max);
                Require(low.x < -0.7f && high.x > 0.7f && low.y > -0.2f && high.y < 0.2f && low.z > -0.002f && high.z < 0.002f,
                    $"The particles stand on the word (x {low.x} .. {high.x}, y {low.y} .. {high.y}, z {low.z} .. {high.z}): {line}");
            }
            else if (Shapes[stage / 2] == "surface") Require(radii.Min() > 0.94f, "Every particle is on the surface: " + line);
            else Require(inner > places.Length / 8 && inner < places.Length * 5 / 8, "The inside is filled: " + line);
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            Time.captureFramerate = 0;
            SessionState.EraseBool(Key);
            if (error != null) File.WriteAllText(ResultPath, report + "FAIL: " + error + "\n");
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
