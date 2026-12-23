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
    /// same effect with decals in place of those draws. Set LIBERAFX_UNITY_VISUAL_CHECK_FIXTURES. Exits the Editor (0 = pass).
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
            }
            catch (Exception error) { failure = error; }
            finally { Application.logMessageReceived -= OnLog; }
            if (failure != null) Debug.LogError("Project renderer FAILED: " + failure);
            else Debug.Log("PASS: a project's renderer that nobody registered is left out, counted and named");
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

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
