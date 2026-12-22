using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #201 stage C: Shared Point Sets in Unity, same expectations as the .NET --shared-chandelier scenario, Unreal's
    /// Libera.Runtime.SharedChandelier and Godot's shared_chandelier_smoke. Three chandeliers carry a Libera Point Source
    /// under one shared name (A: child objects, B: local points, C: SetWorldPoints); ONE effect spawns a flame on every
    /// candle. B is destroyed: its candles read Alive 0 (flames of size 0) during the grace, then they are gone. Before
    /// anything publishes, the effect's read is a dangling read (#203 stage C). #217: the hard dependencies of
    /// dependency-check.unity.lfxp's table (LiberaFxEffectAsset.CheckDependencies).
    /// #367: shared-directions.lfxp on a turned and scaled object reads places, velocities, aims, rotations and radii sent
    /// in Unity's axes and units; every particle is where the fixture says.
    /// Fixtures: LiberaFx.Tests --shared-chandelier-fixtures DIR; set LIBERAFX_UNITY_SHARED_CHANDELIER_FIXTURES=DIR.
    /// Run LiberaFx.Unity.Editor.LiberaSharedChandelierVerification.Run in a dedicated project (no -quit); it exits the Editor.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSharedChandelierVerification
    {
        const string Key = "LiberaSharedChandelierVerification.Active";
        sealed class Chandelier { public string name; public Vector3 position; public List<Vector3> candles = new List<Vector3>(); }
        struct Flame { public Vector3 position; public float size; }

        static LiberaFxEffect effect;
        static readonly List<Chandelier> chandeliers = new List<Chandelier>();
        static readonly Dictionary<string, GameObject> objects = new Dictionary<string, GameObject>();
        static string system, sharedName, removed;
        static Guid sharedId;
        static float rise, life, size, tolerance;
        static int startFrame, step;
        static LiberaFxSpawnableComponent arrows;
        static string arrowSystem;
        static Vector3 arrowOwner;
        static float arrowRadius, arrowTolerance;
        static readonly List<Vector3> arrowTargets = new List<Vector3>();
        static string report = "";
        static string ResultPath => Path.Combine(Directory.GetParent(Application.dataPath).FullName, "shared-chandelier-verification.txt");

        static LiberaSharedChandelierVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void Run()
        {
            File.WriteAllText(ResultPath, "STARTED\n");
            SessionState.SetBool(Key, true);
            EditorSettings.enterPlayModeOptionsEnabled = false;
            EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
        }

        static float F(string text) => float.Parse(text, CultureInfo.InvariantCulture);

        // #217: dependency-check.unity.lfxp's table names a resource the asset's bindings carry, one no project has and one
        // only by its display name: CheckDependencies reports exactly the last two (nothing is loaded).
        static void CheckDependencies(string directory)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "dependency-check.unity.lfxp")));
            const string present = "5f0d6a8e-7c1b-4b2a-9e3d-0a1b2c3d4e5f:2800000", missing = "6a1e7b9f-8d2c-4c3b-af4e-1b2c3d4e5f60:2800000";
            asset.SetResolvedBindings(new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = present, texture = Texture2D.whiteTexture } },
                null, null, null);
            var problems = asset.CheckDependencies();
            var text = string.Join("\n", problems);
            Require(problems.Count == 2 && text.Contains(missing) && text.Contains("Lantern Glass") && !text.Contains(present) &&
                    !text.Contains("builtin:") && !text.Contains("Candle Flame"),
                "The table's missing resource and display-name-only resource are reported, nothing else: " + text);
            asset.SetResolvedBindings(null, null, null, null);
            Require(asset.CheckDependencies().Count == 3, "Without the binding the present resource is missing too.");
            report += "dependency check: " + problems.Count + " problem(s)\n";
            UnityEngine.Object.DestroyImmediate(asset);
        }

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SHARED_CHANDELIER_FIXTURES");
                Require(!string.IsNullOrEmpty(directory) && Directory.Exists(directory), "Set LIBERAFX_UNITY_SHARED_CHANDELIER_FIXTURES.");
                foreach (var line in File.ReadAllLines(Path.Combine(directory, "shared-chandelier.txt")))
                {
                    var w = line.Trim().Split(' ');
                    switch (w[0])
                    {
                        case "system": system = w[1]; break;
                        case "name": sharedName = w[1]; break;
                        case "id": sharedId = new Guid(w[1]); break;
                        case "remove": removed = w[1]; break;
                        case "rise": rise = F(w[1]); break;
                        case "life": life = F(w[1]); break;
                        case "size": size = F(w[1]); break;
                        case "tolerance": tolerance = F(w[1]); break;
                        case "chandelier": chandeliers.Add(new Chandelier { name = w[1], position = new Vector3(F(w[2]), F(w[3]), F(w[4])) }); break;
                        case "candle": chandeliers.Single(c => c.name == w[1]).candles.Add(new Vector3(F(w[2]), F(w[3]), F(w[4]))); break;
                    }
                }
                Require(system != null && sharedName != null && chandeliers.Count == 3, "shared-chandelier.txt is complete.");
                // Fixed 60 fps game time: batchmode frames are far shorter, and the flames rise by game time.
                Time.captureFramerate = 60;
                var camera = new GameObject("Shared chandelier camera").AddComponent<Camera>();
                camera.transform.position = new Vector3(0, 2, -10);
                camera.tag = "MainCamera";
                var bytes = File.ReadAllBytes(Path.Combine(directory, "shared-chandelier.lfxp"));
                // #203 stage C: the package's dependency table names the shared read.
                var dependencies = LiberaFxPackage.ReadDependencies(bytes);
                Require(dependencies.Any(d => d.Kind == LiberaFxDependencyKind.Read && d.Channel == LiberaFxDependencyChannel.Points &&
                                              d.Name == sharedName && d.Id == sharedId),
                    "The dependency table lists the shared points read with its registry id: " + LiberaFxPackage.DescribeDependencies(dependencies));
                report += LiberaFxPackage.DescribeDependencies(dependencies) + "\n";
                CheckDependencies(directory);
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                asset.SetPackageBytes(bytes);
                var owner = new GameObject("Every chandelier's flames");
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok,
                    "Configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "Play: " + effect.LastError);
                startFrame = Time.frameCount;
                EditorApplication.update += Check;
            }
            catch (Exception error) { Finish(error); }
        }

        // Unity axes and metres are the effect's (default basis), so fixture positions are Unity positions.
        static void Spawn()
        {
            foreach (var chandelier in chandeliers)
            {
                var go = new GameObject("Chandelier " + chandelier.name);
                go.transform.position = chandelier.position;
                var source = go.AddComponent<LiberaFxPointSource>();
                source.sharedName = sharedName;
                if (chandelier.name == "A")
                {
                    source.includeChildren = true;
                    foreach (var candle in chandelier.candles)
                    {
                        var child = new GameObject("Candle");
                        child.transform.SetParent(go.transform, false);
                        child.transform.position = candle;
                    }
                }
                else if (chandelier.name == "B") source.localPoints = chandelier.candles.Select(c => c - chandelier.position).ToList();
                else source.SetWorldPoints(chandelier.candles);
                objects[chandelier.name] = go;
            }
        }

        // #374: of three Transforms the second is empty: the third stays point 2, the empty one is warned about once.
        static void CheckMissingPoint()
        {
            var hero = new GameObject("Hero");
            var left = new GameObject("Left").transform;
            var right = new GameObject("Right").transform;
            left.position = new Vector3(-.3f, 0, 0);
            right.position = new Vector3(.3f, 0, 0);
            var hands = hero.AddComponent<LiberaFxPointSource>();
            hands.sharedName = "Hero/Hands";
            hands.points = new List<Transform> { left, null, right };
            var warnings = 0;
            void OnLog(string text, string stack, LogType type) { if (type == LogType.Warning && text.Contains("points[1]")) ++warnings; }
            Application.logMessageReceived += OnLog;
            try { Require(hands.Publish() && hands.Publish(), "A source with an empty entry publishes."); }
            finally { Application.logMessageReceived -= OnLog; }
            Require(warnings == 1, $"The empty entry is warned about once ({warnings}).");
            var places = hands.GetPublishedPoints();
            Require(places.Count == 3 && places[0] == left.position && places[2] == right.position, "The Transform after the empty entry keeps its number.");
            Require(LiberaFxPointSource.GetSharedPointStats("Hero/Hands", out var stats) && stats.publishers == 1 && stats.points == 2,
                $"Only the Transforms that are there count as points ({stats.points}).");
            hands.SetPointAttribute("Alive", new[] { Vector4.one });
            Require(!hands.Publish(), "Alive stays reserved.");
            UnityEngine.Object.DestroyImmediate(hero);
            UnityEngine.Object.DestroyImmediate(left.gameObject);
            UnityEngine.Object.DestroyImmediate(right.gameObject);
        }

        // #367: the values as a Unity game has them (Unity's axes and metres are the effect's).
        static void SpawnArrows()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_SHARED_CHANDELIER_FIXTURES");
            string arrowName = null;
            Vector3 scale = Vector3.one, forward = Vector3.forward, up = Vector3.up;
            List<Vector4> places = new List<Vector4>(), speeds = new List<Vector4>(), aims = new List<Vector4>();
            foreach (var line in File.ReadAllLines(Path.Combine(directory, "shared-directions.txt")))
            {
                var w = line.Trim().Split(' ');
                Vector3 At(int first) => new Vector3(F(w[first]), F(w[first + 1]), F(w[first + 2]));
                switch (w[0])
                {
                    case "system": arrowSystem = w[1]; break;
                    case "name": arrowName = w[1]; break;
                    case "radius": arrowRadius = F(w[1]); break;
                    case "tolerance": arrowTolerance = F(w[1]); break;
                    case "owner": arrowOwner = At(1); break;
                    case "ownerscale": scale = At(1); break;
                    case "forward": forward = At(1); break;
                    case "up": up = At(1); break;
                    case "arrow": places.Add(At(1)); speeds.Add(At(4)); aims.Add(At(7)); arrowTargets.Add(At(10)); break;
                }
            }
            Require(arrowSystem != null && arrowName != null && arrowTargets.Count == 6, "shared-directions.txt is complete.");
            var look = Quaternion.LookRotation(forward, up);
            var source = new GameObject("Arrows").AddComponent<LiberaFxPointSource>();
            source.sharedName = arrowName;
            source.SetWorldPoints(places.Select(place => (Vector3)place));
            source.SetPointAttribute("Velocity", speeds);
            source.SetPointAttribute("Normal", aims);
            source.SetPointAttribute("Rotation", places.Select(_ => new Vector4(look.x, look.y, look.z, look.w)));
            source.SetPointAttribute("Radius", places.Select(_ => new Vector4(arrowRadius, 0, 0, 0)));
            var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "shared-directions.lfxp")));
            var owner = new GameObject("Arrow effect");
            owner.SetActive(false);
            owner.transform.SetPositionAndRotation(arrowOwner, look);
            owner.transform.localScale = scale;
            arrows = owner.AddComponent<LiberaFxSpawnableComponent>();
            Require(arrows.ConfigureForSession(asset, ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>()) == NativeResult.Ok, "Configure the arrows: " + arrows.LastError);
            owner.SetActive(true);
            Require(arrows.Play() == NativeResult.Ok, "Play the arrows: " + arrows.LastError);
        }

        static void CheckArrows()
        {
            var id = new NativeSignal(arrowSystem).Id;
            Require(arrows.InspectCpuParticleCount(id, out var count) == NativeResult.Ok && count > 0, "Read the arrow particles.");
            var found = new HashSet<int>();
            for (uint index = 0; index < count; ++index)
            {
                Require(arrows.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read an arrow particle.");
                var at = arrowOwner + new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ);
                var target = arrowTargets.FindIndex(item => (item - at).magnitude < 2 * arrowTolerance);
                Require(target >= 0, $"The arrow particle at {at:F4} is where no arrow points.");
                Require(Mathf.Abs((float)particle.SizeX - arrowRadius) < 1e-5f, "The radius arrives in metres.");
                found.Add(target);
            }
            Require(found.Count == arrowTargets.Count, $"Every arrow has a particle ({found.Count}).");
            report += $"{count} arrow particles on {found.Count} targets\n";
        }

        static bool OnCandle(Flame flame, Vector3 candle) =>
            Mathf.Abs(flame.position.x - candle.x) < tolerance && Mathf.Abs(flame.position.z - candle.z) < tolerance &&
            flame.position.y > candle.y - tolerance && flame.position.y < candle.y + rise * life + .05f;

        static List<Flame> Flames()
        {
            var id = new NativeSignal(system).Id;
            Require(effect.InspectCpuParticleCount(id, out var count) == NativeResult.Ok, "Read the flame count.");
            var flames = new List<Flame>();
            for (uint index = 0; index < count; ++index)
            {
                Require(effect.InspectCpuParticle(id, index, out var particle) == NativeResult.Ok, "Read a flame.");
                flames.Add(new Flame { position = new Vector3((float)particle.PositionX, (float)particle.PositionY, (float)particle.PositionZ), size = (float)particle.SizeX });
            }
            return flames;
        }

        static void Check()
        {
            try
            {
                var frame = Time.frameCount - startFrame;
                switch (step)
                {
                    case 0 when frame >= 3:
                        var dangling = LiberaFxPointSource.GetUnpublishedSharedPointNames();
                        Require(dangling.Count == 1 && dangling[0] == sharedName, "An unpublished shared name the effect reads dangles: " + string.Join(", ", dangling));
                        CheckMissingPoint();
                        Spawn();
                        SpawnArrows();
                        startFrame = Time.frameCount;
                        step = 1;
                        break;
                    case 1 when frame >= 60:
                    {
                        Require(LiberaFxPointSource.GetUnpublishedSharedPointNames().Count == 0, "A published name no longer dangles.");
                        var flames = Flames();
                        var candles = chandeliers.SelectMany(c => c.candles).ToList();
                        report += $"{flames.Count} flames over {candles.Count} candles\n";
                        Require(flames.Count > 0, "The effect spawns flames.");
                        foreach (var flame in flames)
                            Require(candles.Any(c => OnCandle(flame, c)), $"Flame at {flame.position:F4} sits on no candle.");
                        Require(candles.All(c => flames.Any(f => OnCandle(f, c))), "Every candle of every chandelier has a flame.");
                        Require(flames.All(f => Mathf.Abs(f.size - size) < 1e-5f), "Published candles burn at full size (Alive 1).");
                        Require(LiberaFxPointSource.GetSharedPointStats(sharedName, out var stats) &&
                                stats.publishers == 3 && stats.points == candles.Count && stats.readers == 1,
                            $"Stats: {stats.publishers} publishers, {stats.points} points, {stats.readers} readers.");
                        CheckArrows();
                        UnityEngine.Object.Destroy(objects[removed]);
                        startFrame = Time.frameCount;
                        step = 2;
                        break;
                    }
                    case 2 when frame >= 40:
                    {
                        var gone = chandeliers.Single(c => c.name == removed).candles;
                        var flames = Flames();
                        var onRemoved = flames.Where(f => gone.Any(c => OnCandle(f, c))).ToList();
                        report += $"{onRemoved.Count} flames on the removed candles during the grace\n";
                        Require(onRemoved.Count > 0 && onRemoved.All(f => f.size < 1e-6f), "The removed candles read Alive 0 (size 0) during the grace.");
                        Require(flames.Except(onRemoved).All(f => Mathf.Abs(f.size - size) < 1e-5f), "The other candles keep burning.");
                        startFrame = Time.frameCount;
                        step = 3;
                        break;
                    }
                    case 3 when frame >= 150:
                    {
                        var gone = chandeliers.Single(c => c.name == removed).candles;
                        Require(!Flames().Any(f => gone.Any(c => OnCandle(f, c))), "After the grace the removed candles are gone.");
                        Require(LiberaFxPointSource.GetSharedPointStats(sharedName, out var stats) && stats.publishers == 2, "Two publishers remain.");
                        EditorApplication.update -= Check;
                        File.WriteAllText(ResultPath, report + "PASS: Unity shared chandelier: one effect lights every chandelier's candles\n");
                        Finish(null);
                        break;
                    }
                }
            }
            catch (Exception error) { EditorApplication.update -= Check; Finish(error); }
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }

        static void Finish(Exception error)
        {
            SessionState.EraseBool(Key);
            Time.captureFramerate = 0;
            if (error != null) File.WriteAllText(ResultPath, "FAIL: " + error + "\n" + report);
            EditorApplication.isPlaying = false;
            EditorApplication.delayCall += () => LiberaVerification.End(error == null ? 0 : 1);
        }
    }
}
