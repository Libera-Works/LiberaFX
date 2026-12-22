using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #162 units (docs/design/units.md). Fixture: CommentImageSmokeTests --units-fixtures DIR
    /// (WorldFieldTests.WriteUnitsFixture); LIBERAFX_UNITS_FIXTURES=DIR. units.lfxp plays on an owner with scale 2 that
    /// moves along effect +X at 1 m/s from 2 m; after 60 frames of 1/60 s each Probe particle's Field readings (its
    /// colour) must match units.txt (Core under the Unity and Unreal bases), and each uploaded sprite must sit at effect
    /// x = 5 and 7 m with a height of Size x camera distance x 0.05 m (the Render Graph sizes it by its camera distance).
    /// Runs twice: Unity's own basis (1 unit per metre) and the same axes at 100 units per metre, with the owner and
    /// the camera given in host units; the actor scale is 2 in both (a scale, never a unit conversion).
    /// Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaUnitsVerification
    {
        static readonly List<string> failures = new List<string>();

        public static void Run()
        {
            Exception failure = null;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITS_FIXTURES");
                Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_UNITS_FIXTURES.");
                var bytes = File.ReadAllBytes(Path.Combine(directory, "units.lfxp"));
                var lines = File.ReadAllLines(Path.Combine(directory, "units.txt"))
                    .Select(line => line.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries)).Where(parts => parts.Length > 1).ToArray();
                double[] Values(string[] parts) => parts.Skip(1).Select(value => double.Parse(value, CultureInfo.InvariantCulture)).ToArray();
                var system = lines.Single(parts => parts[0] == "system")[1];
                var owner = Values(lines.Single(parts => parts[0] == "owner"));
                var camera = Values(lines.Single(parts => parts[0] == "camera"));
                var probes = lines.Where(parts => parts[0] == "probe").Select(Values).ToArray();
                foreach (var units in new[] { 1.0, 100.0 })
                    Scenario(bytes, system, owner, camera, probes, units);
            }
            catch (Exception error) { failure = error; }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("Units FAILED: " + failure);
            else Debug.Log("PASS: Unity plays units.lfxp in metres at 1 and 100 units per metre: Field readings, positions and camera-distance sizes match Core");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void Scenario(byte[] bytes, string system, double[] owner, double[] camera, double[][] probes, double units)
        {
            var label = units + " units/m";
            double start = owner[0], speed = owner[1], scale = owner[2];
            var frames = (int)owner[3];
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            // The camera at effect (6, 0, -20) m looking along +Z (Unity's axes; host units).
            var cameraObject = new GameObject("Main Camera") { tag = "MainCamera" };
            var view = cameraObject.AddComponent<Camera>();
            view.farClipPlane = (float)(100 * units);
            var target = new RenderTexture(64, 48, 24);
            cameraObject.transform.position = new Vector3((float)camera[0], (float)camera[1], (float)camera[2]) * (float)units;
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(bytes);
            var gameObject = new GameObject("Units owner");
            gameObject.transform.position = new Vector3((float)(start * units), 0, 0);
            gameObject.transform.localScale = Vector3.one * (float)scale;
            gameObject.SetActive(false);
            var component = gameObject.AddComponent<LiberaFxEffect>();
            var basis = CoordinateBasis.Unity;
            basis.unitsPerMetre = units;
            typeof(LiberaFxEffect).GetField("coordinateBasis", BindingFlags.Instance | BindingFlags.NonPublic)!
                .SetValue(component, basis);
            try
            {
                Require(component.ConfigureForSession(asset, null, true) == NativeResult.Ok, label + ": configuration failed.");
                gameObject.SetActive(true);
                Require(component.Play() == NativeResult.Ok, label + ": units.lfxp does not play: " + component.LastError);
                for (var frame = 1; frame <= frames; ++frame)
                {
                    gameObject.transform.position = new Vector3((float)((start + speed * frame / 60.0) * units), 0, 0);
                    Require(component.AdvancePreview(frame / 60d) == NativeResult.Ok, label + ": advance failed: " + component.LastError);
                    // A frame as a game draws it: the camera renders what was advanced (#135 skips the render data of
                    // draws no camera saw, refreshing them every 8 frames; without this the sprites trail 3 frames).
                    view.targetTexture = target;
                    view.Render();
                    view.targetTexture = null;
                }
                // Field readings, as Core gives them under both bases.
                var nodeId = new NativeSignal(system).Id;
                Require(component.InspectCpuParticleCount(nodeId, out var count) == NativeResult.Ok && count == probes.Length,
                    label + ": both Probe particles live (" + count + ").");
                var sizes = new float[count];
                for (var index = 0u; index < count; ++index)
                {
                    Require(component.InspectCpuParticle(nodeId, index, out var particle) == NativeResult.Ok, label + ": Probe reads.");
                    var reading = new double[] { particle.ColorR, particle.ColorG, particle.ColorB, particle.ColorA };
                    var expected = probes[index];
                    Debug.Log($"UNITS {label} probe {index}: {string.Join(" ", reading)} expected {string.Join(" ", expected)}");
                    Check(reading.Select((value, lane) => Math.Abs(value - expected[lane]) < 2e-3).All(same => same),
                        $"{label} probe {index}: the Field reads the owner's position and scale in metres.");
                    sizes[index] = particle.SizeY;
                }
                // The uploaded sprites: rows 0-2 of each instance are its world matrix (corners +-0.5), host units.
                var renderers = component.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics;
                Require(renderers != null && renderers.Count == 1, label + ": one CPU sprite renderer.");
                renderers[0].ReadInstancesForDiagnostics(out var rows, out _);
                Require(rows.Length == 4 * probes.Length, label + ": two sprite instances (" + rows.Length / 4 + ").");
                var centres = new List<Vector3>();
                for (var instance = 0; instance < probes.Length; ++instance)
                {
                    var world = Matrix4x4.identity;
                    for (var row = 0; row < 3; ++row) world.SetRow(row, rows[instance * 4 + row]);
                    var centre = world.MultiplyPoint3x4(Vector3.zero) / (float)units;
                    var height = ((Vector3)world.GetColumn(1)).magnitude / units;
                    var distance = Vector3.Distance(centre, new Vector3((float)camera[0], (float)camera[1], (float)camera[2]));
                    var expected = sizes.Max() * distance * camera[3];
                    var other = sizes.Min() * distance * camera[3];
                    Debug.Log($"UNITS {label} sprite {instance}: centre {centre} m, height {height} m, expected {other}..{expected} m");
                    Check(Math.Abs(height - expected) < 2e-3 * expected || Math.Abs(height - other) < 2e-3 * other,
                        $"{label} sprite {instance}: Size x camera distance x 0.05 in metres ({height} m).");
                    centres.Add(centre);
                }
                centres.Sort((a, b) => a.x.CompareTo(b.x));
                // Spacing: 1 m local x owner scale 2, and the centres of this frame, exactly (float rounding only).
                Check(Mathf.Abs(centres[1].x - centres[0].x - 2) < 1e-3f,
                    $"{label}: the particles are drawn 2 m apart ({centres[0]}, {centres[1]}).");
                Check(Vector3.Distance(centres[0], new Vector3(5, 0, 0)) < 1e-3f && Vector3.Distance(centres[1], new Vector3(7, 0, 0)) < 1e-3f,
                    $"{label}: the particles are drawn at x = 5 and 7 m ({centres[0]:F5}, {centres[1]:F5}).");
                // Game I/O outputs back to the world: effect (1, 2, 3) m relative to O is O + (1, 2, 3) x units; a vector
                // has no O.
                var origin = component.EffectPositionToWorld(Vector3.zero);
                Check(Vector3.Distance(component.EffectPositionToWorld(new Vector3(1, 2, 3)) - origin,
                        new Vector3(1, 2, 3) * (float)units) < 1e-3f * (float)units,
                    $"{label}: an effect position is a Unity world position (origin {origin}).");
                Check(component.ConvertEffectToWorld(SpatialValueKind.Vector, new double[] { 1, 2, 3 }, out var vector) ==
                        NativeResult.Ok && Math.Abs(vector[0] - units) < 1e-9 && Math.Abs(vector[2] - 3 * units) < 1e-9,
                    $"{label}: an effect vector only scales.");
                Check(component.ConvertEffectToWorld(SpatialValueKind.Rotation, new double[] { 0.1, 0.2, 0.3, 0.9 }, out var rotation) ==
                        NativeResult.Ok && rotation.Length == 4 && Math.Abs(rotation[1] - 0.2) < 1e-9 && Math.Abs(rotation[3] - 0.9) < 1e-9,
                    $"{label}: an effect rotation is Unity's.");
                Check(component.ConvertEffectToWorld(SpatialValueKind.Length, new double[] { 0.25 }, out var length) ==
                        NativeResult.Ok && length.Length == 1 && Math.Abs(length[0] - 0.25 * units) < 1e-9,
                    $"{label}: an effect length only scales.");
                Check(component.ConvertEffectToWorld(SpatialValueKind.Position, new double[] { 1, 2 }, out _) ==
                    NativeResult.InvalidArgument, $"{label}: a wrong width is refused.");
            }
            finally
            {
                component.Stop();
                Object.DestroyImmediate(gameObject);
                Object.DestroyImmediate(cameraObject);
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(asset);
            }
        }

        static void Check(bool condition, string message)
        {
            if (condition) Debug.Log("PASS " + message);
            else { failures.Add(message); Debug.LogError("FAIL " + message); }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
