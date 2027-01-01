using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEngine;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #336 (docs/design/gpu-small-systems.md), the same check as Unreal's Libera.Runtime.GpuStages: a camera's GPU systems share their
    /// stages (every Render Graph, then every sort, then every instance dispatch). One scene of overlapping systems (60 small ones,
    /// sorted ones, a camera-dependent sprite, models, a LOD Fade) is drawn by two cameras with and without the stages from the same
    /// particles, also after one effect stopped and started again: the pictures must be the same, bit for bit. One system alone and
    /// a camera that sees nothing use no stages. An exception while a camera renders, which Unity only logs, fails it. Then the same for the systems of one Render Texture slot (its texture). Set
    /// LIBERAFX_DRAW_ORDER_FIXTURES=DIR and LIBERAFX_RENDER_TARGET_FIXTURE_DIR=DIR. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaGpuStagesVerification
    {
        static readonly (string file, int children)[] Files =
        {
            ("gpu-children-small.lfxp", 60), ("gpu-children-sorted.lfxp", 4), ("per-view-gpu.lfxp", 0), ("per-view-gpu-model.lfxp", 0),
            ("quality-lod-fade-gpu.lfxp", 0)
        };
        static readonly List<Object> owned = new();
        static readonly List<LiberaFxEffect> effects = new();
        static Mesh cube;
        static Material modelMaterial;
        static string logged; // the first exception that Unity caught in a callback of a camera
        static int loggedCount;

        public static void Run()
        {
            var report = "";
            Exception error = null;
            logged = null;
            loggedCount = 0;
            Application.logMessageReceived += OnLog;
            try
            {
                report = Compare();
                report += CompareSlot();
                report += Layer();
            }
            catch (Exception caught) { error = caught; }
            Application.logMessageReceived -= OnLog;
            if (loggedCount != 0) // first: a picture without the systems that threw may be wrong for that reason
                error = new InvalidOperationException($"{loggedCount} exceptions while the cameras rendered, the first: {logged}", error);
            LiberaGpuDrawStages.Enabled = true;
            foreach (var effect in effects)
                if (effect) Release(effect);
            foreach (var item in owned)
                if (item) Object.DestroyImmediate(item);
            if (error != null) Debug.LogError("GPU stages verification FAILED: " + error);
            else Debug.Log(report + "PASS: Unity GPU systems look the same with their stages shared");
            LiberaVerification.End(error == null ? 0 : 1);
        }

        static void OnLog(string text, string stack, LogType type)
        {
            if (type != LogType.Exception) return;
            if (loggedCount++ == 0) logged = text + "\n" + stack;
        }

        static string Compare()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_DRAW_ORDER_FIXTURES.");
            var views = new[] { View(new Vector3(-6, 3, -9)), View(new Vector3(8, 5, 4)) };
            var away = View(new Vector3(0, 500, 0));
            away.transform.rotation = Quaternion.Euler(-90, 0, 0);
            for (var index = 0; index < Files.Length; ++index)
                Add(Path.Combine(directory, Files[index].file), new Vector3(index * 0.3f, 0, index * -0.2f));
            var times = new double[Files.Length]; // since each effect's start; negative: stopped
            void Play(int frames)
            {
                for (var frame = 0; frame < frames; ++frame)
                {
                    LiberaGpuPool.BeginScope();
                    try
                    {
                        for (var index = 0; index < effects.Count; ++index)
                        {
                            if (times[index] < 0) continue;
                            var result = effects[index].AdvancePreview(times[index] += 1.0 / 60);
                            Require(result == NativeResult.Ok, $"Advance {Files[index].file}: {result} {effects[index].LastError}");
                        }
                    }
                    finally { LiberaGpuPool.EndScope(); }
                }
            }
            // Half of the children in one place, so that systems overlap and their draw order shows.
            void Fire(int index)
            {
                for (var child = 0; child < Files[index].children; ++child)
                    Require(effects[index].SendSignal("Child", new Vector3(child % 2 * (child % 10) * 0.4f, 0, child % 2 * (child / 10) * 0.4f)) ==
                        NativeResult.Ok, "Fire Child: " + effects[index].LastError);
            }
            for (var index = 0; index < Files.Length; ++index) Fire(index);

            var report = "";
            void Check(string name)
            {
                foreach (var view in views) Picture(view); // the first render may still prepare materials
                for (var at = 0; at < views.Length; ++at)
                {
                    LiberaGpuDrawStages.Enabled = false;
                    var groups = LiberaGpuDrawStages.Groups;
                    var apart = Picture(views[at]);
                    Require(LiberaGpuDrawStages.Groups == groups, name + ": no shared stages while they are off.");
                    Picture(views[1 - at]); // leaves the other camera's instances in the buffers: the stages must write their own
                    LiberaGpuDrawStages.Enabled = true;
                    var systems = LiberaGpuDrawStages.Systems;
                    var together = Picture(views[at]);
                    Require(LiberaGpuDrawStages.Groups == groups + 1, $"{name}: one group a camera ({LiberaGpuDrawStages.Groups - groups}).");
                    var lit = Enumerable.Range(0, apart.Length / 4).Count(pixel => apart[pixel * 4] + apart[pixel * 4 + 1] + apart[pixel * 4 + 2] > 0.05f);
                    var different = Enumerable.Range(0, apart.Length).Count(value => !apart[value].Equals(together[value]));
                    report += $"{name}, camera {at}: {LiberaGpuDrawStages.Systems - systems} systems, {lit} pixels lit, {different} values differ\n";
                    Require(lit > 100, $"{name}, camera {at}: the effects show ({lit} pixels).");
                    Require(different == 0, $"{name}, camera {at}: the same picture ({different} values differ).");
                }
            }
            Play(45);
            Check("Playing");
            effects[0].Stop();
            times[0] = -1;
            Play(1);
            Check("The small systems stopped");
            Require(effects[0].Play() == NativeResult.Ok, "Play again: " + effects[0].LastError);
            times[0] = 0;
            Fire(0);
            Play(1);
            Check("Started again, first frame");
            Play(45);
            Check("Started again");

            foreach (var effect in effects.Skip(3).Concat(effects.Take(2))) effect.Stop();
            var before = LiberaGpuDrawStages.Groups;
            Picture(views[0]);
            Require(LiberaGpuDrawStages.Groups == before, "One system alone shares no stages.");
            Picture(away);
            Require(LiberaGpuDrawStages.Groups == before, "A camera that sees nothing shares no stages.");
            return report;
        }

        // Sprites and models of several effects in the Distortion slot.
        static string CompareSlot()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_RENDER_TARGET_FIXTURE_DIR");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_RENDER_TARGET_FIXTURE_DIR.");
            foreach (var effect in effects) Release(effect);
            effects.Clear();
            for (var index = 0; index < 8; ++index)
                Add(Path.Combine(directory, index < 6 ? "gpu-distortion.lfxp" : "gpu-model-distortion.lfxp"), new Vector3(index * 0.3f - 1, 0, 0));
            for (var frame = 1; frame <= 45; ++frame)
                foreach (var effect in effects)
                    Require(effect.AdvancePreview(frame / 60.0) == NativeResult.Ok, "Advance: " + effect.LastError);
            var view = View(new Vector3(0, 1, -6));
            float[] Slot()
            {
                view.Render();
                var texture = LiberaFxRenderTargetSlots.GetSlotTexture(view, "Distortion");
                Require(texture, "The slot has a texture.");
                return Read(texture);
            }
            Slot(); // the first render may still prepare materials
            LiberaGpuDrawStages.Enabled = false;
            var apart = Slot();
            view.transform.position += Vector3.right * 3; // leaves other instances in the buffers: the stages must write their own
            view.transform.LookAt(new Vector3(0, 0.8f, 0));
            Slot();
            view.transform.position -= Vector3.right * 3;
            view.transform.LookAt(new Vector3(0, 0.8f, 0));
            LiberaGpuDrawStages.Enabled = true;
            var (groups, systems) = (LiberaGpuDrawStages.Groups, LiberaGpuDrawStages.Systems);
            var together = Slot();
            (groups, systems) = (LiberaGpuDrawStages.Groups - groups, LiberaGpuDrawStages.Systems - systems);
            var lit = Enumerable.Range(0, apart.Length / 4).Count(pixel => Math.Abs(apart[pixel * 4]) + Math.Abs(apart[pixel * 4 + 1]) > 1e-4f);
            var different = Enumerable.Range(0, apart.Length).Count(value => !apart[value].Equals(together[value]));
            var result = $"Slot: {systems} systems in {groups} groups, {lit} texels drawn, {different} values differ\n";
            Require(groups == 1 && systems >= 6, "The slot's systems share their stages once. " + result);
            Require(lit > 100 && different == 0, "The same slot texture. " + result);
            return result;
        }

        // A game moves a playing effect to another layer: the cameras of that one see its GPU particles from the next frame on, as they see those
        // on the CPU.
        static string Layer()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            foreach (var effect in effects) Release(effect);
            effects.Clear();
            foreach (var file in new[] { "per-view-gpu.lfxp", "per-view-gpu-model.lfxp" }) Add(Path.Combine(directory, file), Vector3.zero);
            var view = View(new Vector3(6, 3, -9)); // the cubes of per-view-gpu-model show only to a camera at X 0 or more
            var report = "";
            var time = 0.0;
            foreach (var effect in effects)
            {
                int Lit(int effectLayer, int seenLayer)
                {
                    effect.gameObject.layer = effectLayer;
                    for (var frame = 0; frame < (time == 0 ? 45 : 1); ++frame)
                        Require(effect.AdvancePreview(time += 1.0 / 60) == NativeResult.Ok, "Advance: " + effect.LastError);
                    view.cullingMask = 1 << seenLayer;
                    Picture(view); // the first render may still prepare materials
                    var picture = Picture(view);
                    return Enumerable.Range(0, picture.Length / 4).Count(pixel => picture[pixel * 4] + picture[pixel * 4 + 1] + picture[pixel * 4 + 2] > 0.05f);
                }
                time = 0;
                var (own, other, moved, left) = (Lit(0, 0), Lit(0, 8), Lit(8, 8), Lit(8, 0));
                var result = $"Layer, {effect.name}: pixels lit on its layer {own}, on another {other}; moved there {moved}, and on the old one {left}\n";
                report += result;
                Require(own > 100 && other == 0, "Before it moves. " + result);
                Require(moved > 100 && left == 0, "A playing effect takes its GPU particles to its new layer. " + result);
                Release(effect);
            }
            effects.Clear();
            return report;
        }

        static float[] Picture(Camera view)
        {
            view.Render();
            return Read(view.targetTexture);
        }

        static float[] Read(RenderTexture texture)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = texture;
            var copy = new Texture2D(texture.width, texture.height, TextureFormat.RGBAFloat, false, true);
            copy.ReadPixels(new Rect(0, 0, copy.width, copy.height), 0, 0);
            RenderTexture.active = previous;
            var values = copy.GetRawTextureData<float>().ToArray();
            Object.DestroyImmediate(copy);
            return values;
        }

        static Camera View(Vector3 from)
        {
            var owner = Own(new GameObject("GPU stages view"));
            var view = owner.AddComponent<Camera>();
            view.enabled = false;
            view.clearFlags = CameraClearFlags.SolidColor;
            view.backgroundColor = Color.clear;
            view.targetTexture = Own(new RenderTexture(256, 256, 24, RenderTextureFormat.ARGBHalf));
            view.transform.position = from;
            view.transform.LookAt(new Vector3(0, 0.8f, 0));
            return view;
        }

        // The effect of a package, with a cube for its models.
        static void Add(string path, Vector3 position)
        {
            var bytes = File.ReadAllBytes(path);
            var asset = Own(ScriptableObject.CreateInstance<LiberaFxEffectAsset>());
            asset.SetPackageBytes(bytes);
            var bindings = Own(ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>());
            if (!cube) // the models' mesh and material
            {
                var primitive = Own(GameObject.CreatePrimitive(PrimitiveType.Cube));
                cube = primitive.GetComponent<MeshFilter>().sharedMesh;
                primitive.SetActive(false);
                modelMaterial = Own(new Material(Shader.Find("Libera/GPU Model Unlit")));
            }
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = "/Engine/BasicShapes/Cube.Cube", mesh = cube,
                    defaultMaterials = new[] { modelMaterial } } });
            var owner = Own(new GameObject(Path.GetFileNameWithoutExtension(path)));
            owner.transform.position = position;
            owner.SetActive(false);
            var effect = owner.AddComponent<LiberaFxEffect>();
            Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, $"Configure {path}: {effect.LastError}");
            var settings = new SerializedObject(effect);
            settings.FindProperty("m_MaxActivePerTemplate").intValue = 64;
            settings.FindProperty("m_MemoryBudgetBytesPerTemplate").intValue = 256 * 1024 * 1024;
            settings.ApplyModifiedPropertiesWithoutUndo();
            owner.SetActive(true);
            Require(effect.Play() == NativeResult.Ok, $"Play {path}: {effect.LastError}");
            effects.Add(effect);
        }

        // Edit Mode runs no OnDestroy of a MonoBehaviour that is not ExecuteAlways: release the effect as a game does.
        static void Release(LiberaFxEffect effect) =>
            typeof(LiberaFxEffect).GetMethod("OnDestroy", BindingFlags.NonPublic | BindingFlags.Instance).Invoke(effect, null);

        static T Own<T>(T item) where T : Object
        {
            owned.Add(item);
            return item;
        }

        static void Require(bool condition, string message) { if (!condition) throw new InvalidOperationException(message); }
    }
}
