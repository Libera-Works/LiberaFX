using System;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Point Sets on GPU particles (#103), same expectations as Unreal's Libera.Runtime.PointSetGpu: 64 GPU
    /// particles spawn on the procedural unit Sphere of the Attribute Graph and write Color = (Normal, triangle count).
    /// gpu-point-set-curve.lfxp (#105) spawns on a closed Procedural Spline (radius 2, XZ plane) and writes Color =
    /// (Tangent.x, Tangent.z, global u, length). gpu-point-set-attributes.lfxp (#106) colours the Sphere with Point
    /// Attributes (noise, noise, 1, 1) and writes Color = the point's Color.
    /// Fixtures: CommentImageSmokeTests --point-set-fixtures DIR; set LIBERAFX_UNITY_POINT_SET_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaPointSetGpuVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaPointSetGpuVerification
    {
        const string Key = "LiberaPointSetGpuVerification.Active";
        // The plain fixture, then gpu-point-set-weighted.lfxp (Point Set Weight: only the upper half emits).
        static LiberaFxEffect effect, weightedEffect, curveEffect, curvesEffect, attributesEffect, libraryEffect, softLibraryEffect, swappedEffect;
        static LiberaFxLibraryAsset softLibrary;
        static float startTime;
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "point-set-gpu-verification.txt");

        static LiberaPointSetGpuVerification() => EditorApplication.playModeStateChanged += Changed;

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
                var node = File.ReadAllText(Path.Combine(directory, "gpu-point-set.node.txt")).Trim();
                var camera = new GameObject("Point Set camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 1, -10);
                camera.tag = "MainCamera";
                var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
                var field = typeof(LiberaFxUnityBindingAsset).GetField("gpuPrograms", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                field.SetValue(bindings, new[] { new LiberaFxUnityGpuProgramBinding { nodeId = node, spawnRate = 1, sizeScale = 1 } });
                // #244: soft libraries are imported .lfxpts assets bound to the effect's slot (a lazy reference needs a
                // persistent asset).
                const string libraryFolder = "Assets/LiberaPointSetLibraries";
                AssetDatabase.DeleteAsset(libraryFolder);
                Directory.CreateDirectory(libraryFolder);
                LiberaFxLibraryAsset ImportLibrary(string file)
                {
                    var path = libraryFolder + "/" + file;
                    File.Copy(Path.Combine(directory, file), path);
                    AssetDatabase.ImportAsset(path, ImportAssetOptions.ForceSynchronousImport);
                    var imported = AssetDatabase.LoadAssetAtPath<LiberaFxLibraryAsset>(path);
                    Require(imported != null && imported.IsRegistered, "The library asset registers its content: " + file);
                    return imported;
                }
                LiberaFxEffect Spawn(string file, string soft = null)
                {
                    var bytes = File.ReadAllBytes(Path.Combine(directory, file));
                    bytes[28] = 0; // Root GPU particles need a manually ended root, as on Unreal.
                    var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                    asset.SetPackageBytes(bytes);
                    var owner = new GameObject("Sphere surface " + file);
                    owner.SetActive(false);
                    var spawned = owner.AddComponent<LiberaFxEffect>();
                    Require(spawned.ConfigureForSession(asset, bindings) == NativeResult.Ok, "Configure: " + spawned.LastError);
                    owner.SetActive(true);
                    if (soft != null)
                    {
                        // #215/#244/#290: the effect waits for its unbound slot (Loading, named), then plays bound to the library asset.
                        Require(spawned.Play() == NativeResult.Ok && spawned.State == LiberaFxEffectState.Loading &&
                            !spawned.IsPlaying && spawned.LastError.Contains("'Shapes' ("),
                            "Waits for its soft library: " + spawned.LastError);
                        softLibrary = ImportLibrary(soft);
                        asset.SetSoftLibraries(new[] { new LazyLoadReference<LiberaFxLibraryAsset>(softLibrary) });
                    }
                    Require(spawned.Play() == NativeResult.Ok && spawned.IsPlaying, "Play: " + spawned.State + " " + spawned.LastError);
                    return spawned;
                }
                effect = Spawn("gpu-point-set.lfxp");
                weightedEffect = Spawn("gpu-point-set-weighted.lfxp");
                curveEffect = Spawn("gpu-point-set-curve.lfxp");
                // #116: the same circle as the second of three curves in one set, named by number 4.
                curvesEffect = Spawn("gpu-point-set-curves.lfxp");
                attributesEffect = Spawn("gpu-point-set-attributes.lfxp");
                // Soft first: while the hard effect plays, its package holds the same content (content-addressed), so a
                // soft reader would find it without the library asset.
                softLibraryEffect = Spawn("gpu-point-set-library-soft.lfxp", "gpu-point-set-library.lfxpts");
                // #244 swap: another library of the same output (a sphere of radius 0.5) bound to the same slot.
                swappedEffect = Spawn("gpu-point-set-library-soft.lfxp", "gpu-point-set-library-small.lfxpts");
                libraryEffect = Spawn("gpu-point-set-library.lfxp");
                startTime = Time.time;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        static void Check()
        {
            if (Time.time < startTime + 0.5f) return; // batchmode frames are short: wait in game time
            EditorApplication.update -= Check;
            try
            {
                var report = Verify(effect, false) + Verify(weightedEffect, true) + VerifyCurve(curveEffect) + VerifyCurve(curvesEffect) + VerifyAttributes(attributesEffect) +
                    "library: " + Verify(libraryEffect, false) + "soft library: " + Verify(softLibraryEffect, false) +
                    "swapped library: " + Verify(swappedEffect, false, 0.5f);
                File.WriteAllText(ResultPath, report + "PASS: Unity GPU Point Sets match Unreal\n");
                Finish(null);
            }
            catch (Exception error) { Finish(error); }
        }

        static string Verify(LiberaFxEffect effect, bool weighted, float scale = 1)
        {
            {
                var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
                Require(gpu.Length == 1, "The effect runs one GPU Particle.");
                var particles = new LiberaGpuParticle[gpu[0].Capacity];
                gpu[0].ReadbackForDiagnostics(particles);
                var alive = particles.Where(p => p.Alive).ToArray();
                Vector3 Position(LiberaGpuParticle p) => p.Position;
                Vector3 Normal(LiberaGpuParticle p) => new Vector3(p.Color.x, p.Color.y, p.Color.z);
                var onSphere = alive.Count(p => Position(p).magnitude / scale > 0.95f && Position(p).magnitude / scale < 1.001f);
                var outward = alive.Count(p => Mathf.Abs(Normal(p).magnitude - 1) < 1e-3f &&
                    Vector3.Dot(Position(p), Normal(p)) > 0.9f * Position(p).magnitude);
                var triangles = alive.Count(p => p.Color.w > 100);
                var report = $"alive {alive.Length}, on sphere {onSphere}, outward {outward}, triangles {triangles}";
                if (alive.Length > 0)
                    report += $", y {alive.Min(p => p.Position.y):F4} .. {alive.Max(p => p.Position.y):F4}, particle 0 {Position(alive[0])} normal {Normal(alive[0])} count {alive[0].Color.w}";
                report += "\n";
                Require(alive.Length == 64, "Every particle is alive: " + report);
                Require(onSphere == 64, "Every particle lies on the unit Sphere: " + report);
                Require(outward == 64, "Every normal is unit length and points outward: " + report);
                Require(triangles == 64, "Point Set Info counts the Sphere's triangles: " + report);
                if (weighted)
                    Require(alive.Min(p => p.Position.y) >= -1e-3f && alive.Max(p => p.Position.y) > 0.3f,
                        "Weighted particles stay on the upper half: " + report);
                else
                    Require(alive.Min(p => p.Position.y) < -0.3f * scale && alive.Max(p => p.Position.y) > 0.3f * scale, "Particles spread over the Sphere: " + report);
                return report;
            }
        }

        static string VerifyCurve(LiberaFxEffect effect)
        {
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, "The curve effect runs one GPU Particle.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            var alive = particles.Where(p => p.Alive).ToArray();
            var onCurve = alive.Count(p => Mathf.Abs(new Vector2(p.Position.x, p.Position.z).magnitude - 2) < 0.03f && Mathf.Abs(p.Position.y) < 1e-3f);
            var roundTangent = alive.Count(p => Mathf.Abs(p.Color.x * p.Position.x + p.Color.y * p.Position.z) < 0.1f &&
                Mathf.Abs(p.Color.x * p.Color.x + p.Color.y * p.Color.y - 1) < 1e-3f);
            var curveU = alive.Count(p =>
            {
                var angle = Mathf.Repeat(Mathf.Atan2(p.Position.z, p.Position.x) / (2 * Mathf.PI), 1);
                var around = Mathf.Abs(angle - p.Color.z);
                return Mathf.Min(around, 1 - around) < 0.01f;
            });
            var curveLength = alive.Count(p => Mathf.Abs(p.Color.w - p.Color.z * 12.5118885f) < 0.01f);
            var quadrants = new int[4];
            foreach (var p in alive) ++quadrants[(p.Position.x >= 0 ? 0 : 1) + (p.Position.z >= 0 ? 0 : 2)];
            // The uniform pick spreads the 64 of the burst at global u = k / 64, one particle a slot.
            var spread = new int[64];
            foreach (var p in alive)
            {
                var slot = p.Color.z * 64;
                var nearest = Mathf.RoundToInt(slot);
                if (Mathf.Abs(slot - nearest) < 0.02f && nearest >= 0) ++spread[nearest % 64];
            }
            var report = $"curve: alive {alive.Length}, on curve {onCurve}, tangent {roundTangent}, u {curveU}, length {curveLength}, quadrants {string.Join(" ", quadrants)}";
            if (alive.Length > 0) report += $", particle 0 {alive[0].Position} color {alive[0].Color}";
            report += "\n";
            Require(alive.Length == 64, "Every particle is alive: " + report);
            Require(onCurve == 64, "Every particle lies on the circle: " + report);
            Require(roundTangent == 64, "Every tangent runs round the circle: " + report);
            Require(curveU == 64, "Global u follows the angle: " + report);
            Require(curveLength == 64, "Length = global u x curve length: " + report);
            Require(quadrants.Min() >= 4, "Particles go round the circle: " + report);
            Require(spread.Count(n => n == 1) == 64, "The uniform pick puts one particle at every k / 64: " + report);
            return report;
        }

        static string VerifyAttributes(LiberaFxEffect effect)
        {
            var gpu = effect.GetComponentsInChildren<LiberaGpuParticleRuntime>();
            Require(gpu.Length == 1, "The Point Attributes effect runs one GPU Particle.");
            var particles = new LiberaGpuParticle[gpu[0].Capacity];
            gpu[0].ReadbackForDiagnostics(particles);
            var alive = particles.Where(p => p.Alive).ToArray();
            var onSphere = alive.Count(p => p.Position.magnitude is > 0.95f and < 1.001f);
            var coloured = alive.Count(p => p.Color.x >= -1e-4f && p.Color.x <= 1.0001f && Mathf.Abs(p.Color.x - p.Color.y) < 1e-4f &&
                Mathf.Abs(p.Color.z - 1) < 1e-4f && Mathf.Abs(p.Color.w - 1) < 1e-4f);
            var palest = alive.Length > 0 ? alive.Min(p => p.Color.x) : 0;
            var reddest = alive.Length > 0 ? alive.Max(p => p.Color.x) : 0;
            var report = $"attributes: alive {alive.Length}, on sphere {onSphere}, coloured {coloured}, red {palest} .. {reddest}";
            if (alive.Length > 0) report += $", particle 0 color {alive[0].Color}";
            report += "\n";
            Require(alive.Length == 64, "Every particle is alive: " + report);
            Require(onSphere == 64, "Every particle lies on the unit Sphere: " + report);
            Require(coloured == 64, "Every particle has the Point Attributes colour (noise, noise, 1, 1): " + report);
            Require(reddest - palest > 0.1f, "The noise colour varies over the Sphere: " + report);
            return report;
        }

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
