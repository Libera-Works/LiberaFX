using System;
using System.IO;
using System.Linq;
using UnityEditor.SceneManagement;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #302 a project's own renderer that nobody registered (project-renderer.lfxp, Tests/ProjectRendererFixture.cs), as Godot's
    /// project_renderer_smoke and Unreal's Libera.Runtime.ProjectRendererMissing: the effect plays and its decal is placed, the two
    /// draws of the project's renderer are not. They are counted when their scope starts (the root and one instance of a group),
    /// the statistics name the renderer, and one warning says it, once per name and run. project-renderer.decal.lfxp is the
    /// same effect with decals in place of those draws. Then the test registers the renderer, while an effect plays and before:
    /// what its code is told, in which order, and that it may unregister itself and end its effect. Set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaProjectRendererVerification
    {
        const string Renderer = "tests.renderers.fx/Rings";

        public static void Run()
        {
            Exception failure = null;
            var warnings = 0;
            void OnLog(string text, string stack, LogType type)
            {
                if (type == LogType.Warning && text.Contains("no renderer '" + Renderer + "' is registered, so its draw is left out.")) ++warnings;
            }
            Application.logMessageReceived += OnLog;
            try
            {
                var directory = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES");
                Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES.");
                EditorSceneManager.NewScene(NewSceneSetup.DefaultGameObjects, NewSceneMode.Single);
                if (!LiberaFxDecalProjectors.Available) Debug.Log("OBS: decals not counted, this project has no URP DecalProjector.");
                Check(directory, "project-renderer.decal.lfxp", 9, 0);
                Require(warnings == 0, "No warning without a project's renderer, got " + warnings);
                Check(directory, "project-renderer.lfxp", 1, 2);
                Check(directory, "project-renderer.lfxp", 1, 2);
                Require(warnings == 1, "One warning per name and run, got " + warnings);
                Registered(directory);
            }
            catch (Exception error) { failure = error; }
            finally { Application.logMessageReceived -= OnLog; }
            if (failure != null) Debug.LogError("Project renderer FAILED: " + failure);
            else Debug.Log("PASS: a project's renderer draws what it is given; one that nobody registered is left out, counted and named");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        static void Check(string directory, string file, int decals, ulong left)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var owner = new GameObject(file);
            LiberaFxEffect effect = null;
            try
            {
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, file)));
                owner.SetActive(false);
                effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, file + ": configure: " + effect.LastError);
                effect.SkipUnseenDraws = false;
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, file + ": play: " + effect.LastError);
                for (var frame = 1; frame <= 4; ++frame)
                    Require(effect.AdvancePreview(frame / 60d) == NativeResult.Ok, file + ": advance: " + effect.LastError);
                var placed = owner.GetComponentsInChildren<Transform>().Count(item => item.name.StartsWith("Libera FX decal", StringComparison.Ordinal));
                var statistics = effect.Statistics;
                var count = statistics.Counters.Single(counter => counter.Id == "rendererMissing").Value;
                var names = string.Join(", ", statistics.MissingRenderers);
                Debug.Log($"OBS: {file}: {placed} decals, {count} draws left out, missing: {names}");
                if (LiberaFxDecalProjectors.Available) Require(placed == decals, $"{file}: {decals} decals are placed, got {placed}.");
                Require(count == left, $"{file}: {left} draws are counted as left out, got {count}.");
                Require(names == (left == 0 ? "" : Renderer), $"{file}: the statistics name the renderer once, got '{names}'.");
            }
            finally
            {
                if (effect) effect.Stop();
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
                Object.DestroyImmediate(bindings);
            }
        }

        const string TypeId = "30200000-0000-4000-8000-000000000001";

        sealed class Rings : ILiberaRenderer
        {
            internal static readonly System.Collections.Generic.List<Rings> All = new System.Collections.Generic.List<Rings>();
            internal static Action<Rings, LiberaRendererFrame> Drawing;
            internal int begun, drawn, ended;
            internal LiberaRendererSetup setup;
            internal Vector3[] places = Array.Empty<Vector3>();

            public void Begin(LiberaRendererSetup given)
            {
                All.Add(this);
                setup = given;
                ++begun;
            }

            public void Draw(LiberaRendererFrame frame)
            {
                ++drawn;
                places = new Vector3[frame.Count];
                if (frame.Count != 0) frame.Column<Vector3>("position").CopyTo(places);
                for (var index = 0; index < places.Length; ++index) places[index] += frame.Origin;
                Drawing?.Invoke(this, frame);
            }

            public void End() => ++ended;
        }

        static void Registered(string directory)
        {
            void Register() => LiberaRenderers.Register(Renderer, TypeId, () => new Rings());
            try
            {
                LiberaRenderers.Register(Renderer, "30200000-0000-4000-8000-000000000002", () => new Rings());
                Play(directory, effect =>
                {
                    Step(effect, 1);
                    Require(Rings.All.Count == 0 && effect.Statistics.MissingRenderers.Count == 1, "The typeId is checked, too.");
                    Register(); // while the effect plays
                    Step(effect, 2);
                    Require(Rings.All.Count == 2 && effect.Statistics.MissingRenderers.Count == 0, "One object for each draw of each instance, got " + Rings.All.Count);
                    Step(effect, 3);
                    foreach (var one in Rings.All)
                        Require(one.begun == 1 && one.drawn == 2 && one.ended == 0, $"Once begun, drawn each frame: {one.begun}, {one.drawn}, {one.ended}");
                    var root = Rings.All.Single(one => one.places.Length == 5);
                    var cell = Rings.All.Single(one => one.places.Length == 3);
                    var row = root.places.OrderBy(place => place.x).ToArray(); // they come from far to near, so not in the order of their row
                    for (var index = 1; index < 5; ++index)
                        Require(Mathf.Abs(Vector3.Distance(row[index - 1], row[index]) - 1) < 1e-3f, "The particles stand 1 m apart.");
                    Require(Mathf.Abs(Vector3.Distance(cell.places[0], cell.places[2]) - 4) < 1e-3f, "The Draw Matrix applies: 2 m apart.");
                    Require(root.setup.Effect == effect, "The setup names the effect.");
                    Require(root.setup.Int("rings") == 3 && root.setup.Bool("filled") && root.setup.Text("label") == "A" &&
                        root.setup.Vector("tint") == new Vector4(1, 0.5f, 0.25f, 1) && root.setup.Float("none", 7) == 7, "The card's own parameters.");
                    var early = Rings.All.ToArray();
                    effect.transform.localScale = new Vector3(2, 2, 2);
                    Register(); // again, as a reload does
                    Step(effect, 4);
                    Require(early.All(one => one.ended == 1) && Rings.All.Count == 4, "A second registration replaces the running draws.");
                    Require(Rings.All[2].setup.Parent.lossyScale == Vector3.one, "The parent has no scale of its owner.");
                    LiberaRenderers.Unregister(Renderer);
                    Step(effect, 5);
                    Require(Rings.All.All(one => one.ended == 1), "Unregistered: every draw has ended.");
                });

                LiberaRenderers.Register(Renderer, TypeId, () => new global::Rings()); // the guide's sample
                Play(directory, effect =>
                {
                    Step(effect, 1);
                    Require(effect.GetComponentsInChildren<MeshRenderer>().Count(item => item.sharedMaterial && item.name == "Sphere") == 8,
                        "The sample of the guide shows a sphere for each of the 5 and 3 particles.");
                });

                Rings.All.Clear();
                Register();
                global::Unity.Collections.NativeArray<float> kept = default;
                Play(directory, effect =>
                {
                    Step(effect, 1);
                    Rings.Drawing = (one, frame) =>
                    {
                        kept = frame.Ages;
                        LiberaRenderers.Unregister(Renderer);
                        effect.Stop();
                        Require(frame.Ids.Length == one.places.Length && one.ended == 0, "What the code uses lives until it returns.");
                    };
                    effect.AdvancePreview(2 / 60d);
                    Require(Rings.All.Count == 2 && Rings.All.All(one => one.ended == 1), "An effect that its renderer stops ends each object once.");
                });
                var refused = false;
                try { _ = kept[0]; }
                catch (Exception) { refused = true; }
                Require(refused, "In the Editor an array of a past frame throws.");

                Rings.All.Clear();
                Register();
                var logged = 0;
                void Count(string text, string stack, LogType type) { if (text.Contains("the renderer '" + Renderer + "' of this project failed")) ++logged; }
                Application.logMessageReceived += Count;
                Rings.Drawing = (one, frame) => throw new InvalidOperationException("the test refuses it");
                try
                {
                    Play(directory, effect =>
                    {
                        for (var frame = 1; frame < 4; ++frame) Step(effect, frame);
                        Require(logged == 1 && Rings.All.All(one => one.ended == 1), "An error is logged once, its draws end, and the effect plays on.");
                    });
                }
                finally { Application.logMessageReceived -= Count; }
            }
            finally
            {
                Rings.Drawing = null;
                LiberaRenderers.Unregister(Renderer);
            }
        }

        static void Step(LiberaFxEffect effect, int frame) =>
            Require(effect.AdvancePreview(frame / 60d) == NativeResult.Ok, "advance: " + effect.LastError);

        static void Play(string directory, Action<LiberaFxEffect> then)
        {
            var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var owner = new GameObject("project renderer");
            try
            {
                asset.SetPackageBytes(File.ReadAllBytes(Path.Combine(directory, "project-renderer.lfxp")));
                owner.SetActive(false);
                var effect = owner.AddComponent<LiberaFxEffect>();
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, "configure: " + effect.LastError);
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, "play: " + effect.LastError);
                then(effect);
                effect.Stop();
            }
            finally
            {
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(asset);
                Object.DestroyImmediate(bindings);
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
