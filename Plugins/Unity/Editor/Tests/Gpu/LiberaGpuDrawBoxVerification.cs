using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #413 (docs/design/bounds.md, "What the preview measures"), the same check as Godot's draw_box_smoke: where GPU renderers draw,
    /// against their Bounds. The fixtures of CommentImageSmokeTests --bounds-fixtures: bounds-draw-sprite and bounds-draw-model draw
    /// every particle at (7, 0, 0) of the world, bounds-draw-inside at its origin, bounds-draw-ribbon is a trail of moving particles.
    /// bounds-draw-grows is a Procedural Model that gets 2 m deep in the first second.
    /// The owner is moved and turned, so its space (that of the Bounds) differs from the world. A game measures nothing; each box is
    /// around the place where the particles are; the preview's message carries it. Set LIBERAFX_BOUNDS_FIXTURES=DIR.
    /// Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaGpuDrawBoxVerification
    {
        public static void Run()
        {
            Exception failure = null;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            if (failure != null) Debug.LogError("GPU draw boxes FAILED: " + failure);
            else Debug.Log("PASS: Unity measures where GPU sprites, models and ribbons are drawn");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        [Serializable] sealed class Name { public string node, renderer; }
        [Serializable] sealed class Names { public Name sprite, model, grows, inside, ribbon; }

        static void Verify()
        {
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_BOUNDS_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Set LIBERAFX_BOUNDS_FIXTURES.");
            var names = JsonUtility.FromJson<Names>(File.ReadAllText(Path.Combine(directory, "bounds-draw.json")));
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var camera = new GameObject("Main Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.farClipPlane = 100;
            camera.transform.position = new Vector3(3, 3, -30);
            camera.transform.LookAt(new Vector3(3, 0, 0));
            var target = new RenderTexture(64, 48, 24);
            var objects = new List<Object>();

            // Plays a fixture for a second; boxes: what its preview measures, or null for a game.
            Transform Play(string name, LiberaGpuDrawBoxes boxes)
            {
                var asset = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
                var package = File.ReadAllBytes(Path.Combine(directory, "bounds-draw-" + name + ".lfxp"));
                asset.SetPackageBytes(package);
                var bindings = LiberaPerViewVerification.GpuBindings(package);
                var owner = new GameObject(name);
                objects.Add(asset);
                objects.Add(bindings);
                objects.Add(owner);
                owner.SetActive(false);
                owner.transform.SetPositionAndRotation(new Vector3(3, 0, -2), Quaternion.Euler(0, 90, 0));
                var effect = owner.AddComponent<LiberaFxEffect>();
                effect.DrawBoxes = boxes;
                Require(effect.ConfigureForSession(asset, bindings, true) == NativeResult.Ok, name + ": configuration failed.");
                owner.SetActive(true);
                Require(effect.Play() == NativeResult.Ok, name + " does not play: " + effect.LastError);
                for (var index = 1; index <= 60; ++index)
                {
                    Require(effect.AdvancePreview(index / 60d) == NativeResult.Ok, name + ": advance failed: " + effect.LastError);
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                    AsyncGPUReadback.WaitAllRequests(); // so that every frame is measured
                }
                effect.Stop();
                owner.SetActive(false);
                return owner.transform;
            }

            (Vector3 min, Vector3 max, Vector3 nearMin, Vector3 nearMax) Measured(LiberaGpuDrawBoxes boxes, string label, Name name)
            {
                var found = boxes.Boxes.Where(item => item.key == (name.node, name.renderer, false)).ToArray();
                Require(found.Length == 1, label + " is not measured: " + string.Join(", ", boxes.Boxes.Select(item => item.key)));
                var corners = found[0].box.Corners();
                Vector3 Of(int first) => new Vector3((float)corners[first], (float)corners[first + 1], (float)corners[first + 2]);
                return (Of(0), Of(3), Of(6), Of(9));
            }

            try
            {
                Play("sprite", null); // a game: nothing to measure with, and nothing fails
                foreach (var (label, name, x) in new[] { ("sprite", names.sprite, 7f), ("model", names.model, 7f), ("grows", names.grows, 7f), ("inside", names.inside, 0f) })
                {
                    var boxes = new LiberaGpuDrawBoxes();
                    try
                    {
                        var owner = Play(label, boxes);
                        var (min, max, nearMin, nearMax) = Measured(boxes, label, name);
                        var expected = owner.InverseTransformPoint(new Vector3(x, 0, 0));
                        Debug.Log($"DRAW BOX {label}: {min} to {max}, expected around {expected}");
                        Require(((min + max) / 2 - expected).magnitude < 0.01f, label + ": the box is not around the place where it is drawn.");
                        Require((max - min).magnitude > 0.01f && (max - min).magnitude < 4, label + ": the box has a wrong size.");
                        // #574: a Procedural Model that gets 2 m deep in the first second.
                        var size = max - min;
                        Require(label != "grows" || Mathf.Max(size.x, size.y, size.z) > 1.8f, "grows: the box is not as deep as the model has become: " + size);
                        var near = expected - owner.InverseTransformPoint(camera.transform.position);
                        Require(((nearMin + nearMax) / 2 - near).magnitude < 0.01f, label + ": the box around the camera is wrong: " + nearMin + " to " + nearMax);
                    }
                    finally { boxes.Dispose(); }
                }
                var trail = new LiberaGpuDrawBoxes();
                try
                {
                    Play("ribbon", trail);
                    var (min, max, _, _) = Measured(trail, "ribbon", names.ribbon);
                    var size = max - min;
                    Debug.Log($"DRAW BOX ribbon: {min} to {max}");
                    Require(size.x > 0.5f && size.y > 0.5f && size.z > 0.5f && size.magnitude < 100, "ribbon: no box around the trails.");
                    var player = new GameObject("message").AddComponent<LiberaFxEffect>();
                    objects.Add(player.gameObject);
                    // What the editor reads of it: Tests/RendererBoxTests.cs.
                    var message = LiberaFxTestPreviewLink.Message(LiberaFxPreviewStatistics.Read(new[] { player }, null, trail), 7);
                    Require(message.Contains("\"boxes\":[{\"node\":\"" + names.ribbon.node + "\",\"renderer\":\"" + names.ribbon.renderer +
                        "\",\"camera\":false,\"min\":["), "the preview's message does not carry the box: " + message);
                }
                finally { trail.Dispose(); }
            }
            finally
            {
                foreach (var item in objects) Object.DestroyImmediate(item);
                target.Release();
                Object.DestroyImmediate(target);
            }
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
