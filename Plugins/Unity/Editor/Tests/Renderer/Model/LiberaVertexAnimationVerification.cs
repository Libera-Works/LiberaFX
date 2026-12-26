using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #351 Vertex Animation. (1) The compute step puts every vertex of the two files of the Core test where Core's own pose has it,
    /// at any time and in a mirrored basis too. (2) The effect of the Godot smoke, in the built-in pipeline and URP: a box of eight
    /// cubes breaks, played in four ways; at 2.5 s the Direct Draw in the middle of the clip (the time of the effect), the particle
    /// that was born at 0.25 s and lives for ever at a quarter, the one whose pin Animation holds 0.75 there, and the one without a
    /// loop at its end. (3) The same boxes drawn by four GPU particles. The outer edge of a box is 0.49 m from its middle when whole and 1.24 m when broken.
    /// </summary>
    public static class LiberaVertexAnimationVerification
    {
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_vertex_animation_read(byte[] bytes, ulong size, out IntPtr animation);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_vertex_animation_info(IntPtr animation, out NativeVertexAnimationInfo info);
        [DllImport("liberafx_native", CallingConvention = CallingConvention.Cdecl)]
        private static extern int libera_vertex_animation_pose(IntPtr animation, float frame, out LiberaProceduralView mesh);

        public static void Run()
        {
            Exception failure = null;
            var pipeline = GraphicsSettings.defaultRenderPipeline;
            var quality = QualitySettings.renderPipeline;
            try
            {
                var files = Environment.GetEnvironmentVariable("LIBERAFX_VERTEX_ANIMATION_FILES");
                Require(Directory.Exists(files ?? ""), "Supply LIBERAFX_VERTEX_ANIMATION_FILES.");
                foreach (var name in new[] { "Flag.lfbk", "BreakingBox.lfbk" })
                {
                    Poses(Path.Combine(files, name), CoordinateBasis.Unity);
                    Poses(Path.Combine(files, name), CoordinateBasis.Godot);
                    Poses(Path.Combine(files, name), CoordinateBasis.Unreal);
                }
                LiberaVisualScene.UsePipeline(null);
                Draw("built-in", false);
                Draw("built-in GPU", true);
                var urp = LiberaVisualScene.CreateUrp(out var note);
                if (urp)
                {
                    LiberaVisualScene.UsePipeline(urp);
                    Draw("URP", false);
                    Draw("URP GPU", true);
                }
                else
                {
                    Require(Environment.GetEnvironmentVariable("LIBERAFX_VERTEX_ANIMATION_REQUIRE_URP") != "1", "URP is required: " + note);
                    Debug.Log("Vertex Animation: URP was not drawn: " + note);
                }
            }
            catch (Exception error) { failure = error; }
            finally
            {
                GraphicsSettings.defaultRenderPipeline = pipeline;
                QualitySettings.renderPipeline = quality;
            }
            if (failure != null) Debug.LogError("Vertex Animation FAILED: " + failure);
            else Debug.Log("PASS: a Vertex Animation moves as Core's pose, and plays with the effect's time, a particle's age, its pin, and stops without a loop");
            LiberaVerification.End(failure == null ? 0 : 1);
        }

        private static void Poses(string path, CoordinateBasis basis)
        {
            var bytes = File.ReadAllBytes(path);
            Require(libera_vertex_animation_read(bytes, (ulong)bytes.Length, out var animation) == 0, path + " is not read.");
            Require(libera_vertex_animation_info(animation, out var info) == 0, path + " says nothing about itself.");
            // The description frees the animation in a player; here nobody else does.
            var definition = new LiberaFxProceduralDefinition { kind = "VertexAnimation", nodeId = path, animation = animation };
            LiberaFxProceduralResource resource = null;
            LiberaFxCpuModelExpansion expansion = null;
            ComputeBuffer instances = null, places = null;
            try
            {
                resource = new LiberaFxProceduralResource(null, definition, null, basis);
                expansion = new LiberaFxCpuModelExpansion(resource.mesh, true, resource.Movement);
                var shown = new[] { 0f, 0.31f, 0.5f, 0.987f, 1f, 1.25f };
                var rows = new Vector4[shown.Length * 4];
                var values = new Vector4[shown.Length * 2];
                for (var copy = 0; copy < shown.Length; ++copy)
                {
                    rows[copy * 4] = new Vector4(1, 0, 0, copy * 3);
                    rows[copy * 4 + 1] = new Vector4(0, 1, 0, 0);
                    rows[copy * 4 + 2] = new Vector4(0, 0, 1, 0);
                    values[copy * 2 + 1] = new Vector4(9, 9, shown[copy], 9);
                }
                instances = new ComputeBuffer(rows.Length, 16);
                instances.SetData(rows);
                places = new ComputeBuffer(values.Length, 16);
                places.SetData(values);
                expansion.Expand(instances, shown.Length, new Bounds(Vector3.zero, Vector3.one * 1000), places, 2, 1);
                expansion.Read(shown.Length, out var found, out _);
                var toHost = basis.EffectToHostMatrix();
                var units = toHost.GetColumn(0).magnitude;
                var worst = 0f;
                for (var copy = 0; copy < shown.Length; ++copy)
                {
                    var place = shown[copy];
                    var frame = info.loop != 0 ? (place - Mathf.Floor(place)) * info.frameCount : Mathf.Clamp01(place) * (info.frameCount - 1);
                    Require(libera_vertex_animation_pose(animation, frame, out var pose) == 0 && pose.vertexCount == info.vertexCount, "no pose");
                    var vertices = new float[info.vertexCount * 18]; // LiberaProceduralVertex: the place comes first
                    Marshal.Copy(pose.vertices, vertices, 0, vertices.Length);
                    for (var vertex = 0; vertex < info.vertexCount; ++vertex)
                    {
                        var wanted = toHost.MultiplyPoint3x4(new Vector3(vertices[vertex * 18], vertices[vertex * 18 + 1], vertices[vertex * 18 + 2])) + new Vector3(copy * 3, 0, 0);
                        var at = found[copy * (int)info.vertexCount + vertex];
                        worst = Mathf.Max(worst, (wanted - at).magnitude / units);
                        var local = at - new Vector3(copy * 3, 0, 0);
                        var box = resource.Movement.bounds;
                        box.Expand(units * 0.001f);
                        Require(box.Contains(local), Path.GetFileName(path) + ": a vertex at " + local + " is outside the box " + box);
                    }
                }
                Debug.Log("OBS " + Path.GetFileName(path) + " with axes " + basis.axisX + " " + basis.axisY + " " + basis.axisZ + ": worst distance to Core's pose " + worst + " m");
                Require(worst < 5e-4f, Path.GetFileName(path) + ": a vertex is " + worst + " m from Core's pose.");
            }
            finally
            {
                instances?.Release();
                places?.Release();
                expansion?.Dispose();
                resource?.Dispose();
                LiberaFxVertexAnimation.libera_vertex_animation_release(animation);
            }
        }

        // gpu: the same boxes, each drawn by one GPU particle.
        private static void Draw(string name, bool gpu)
        {
            var variable = gpu ? "LIBERAFX_VERTEX_ANIMATION_GPU_FIXTURE" : "LIBERAFX_VERTEX_ANIMATION_FIXTURE";
            var path = Environment.GetEnvironmentVariable(variable);
            Require(Path.IsPathRooted(path ?? "") && File.Exists(path), "Supply " + variable + ".");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            package.SetPackageBytes(File.ReadAllBytes(path));
            var bindings = ScriptableObject.CreateInstance<LiberaFxUnityBindingAsset>();
            var owner = new GameObject("Vertex Animation");
            owner.SetActive(false);
            var component = owner.AddComponent<LiberaFxEffect>();
            Require(component.ConfigureForSession(package, bindings, true) == NativeResult.Ok, "The package is refused: " + component.LastError);
            var camera = new GameObject("Main Camera") { tag = "MainCamera" }.AddComponent<Camera>();
            camera.transform.position = new Vector3(0, 0, -10);
            camera.orthographic = true;
            camera.orthographicSize = 2.25f;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            var target = new RenderTexture(640, 240, 24);
            var pixels = new Texture2D(640, 240, TextureFormat.RGBA32, false);
            camera.targetTexture = target;
            try
            {
                owner.SetActive(true);
                Require(component.Play() == NativeResult.Ok, "The effect does not play: " + component.LastError);
                for (var frame = 1; frame <= 75; ++frame)
                {
                    Require(component.AdvancePreview(frame / 30d) == NativeResult.Ok && string.IsNullOrEmpty(component.LastError),
                        "The effect stopped at " + frame / 30d + " s: " + component.LastError);
                    Render(camera, target, pixels); // every frame: a card that no camera saw for two frames is not built (#135)
                    if (frame != 6 && frame != 75) continue;
                    LiberaTestCapture.Save(pixels, name + " " + frame);
                    // Where the outer edge of each box is; -1: it is not born yet.
                    Boxes(name, camera, pixels, frame, frame == 6 ? new[] { 0.2f, -1f, 0.75f, 0.2f } : new[] { 0.5f, 0.25f, 0.75f, 1f });
                }
                if (!gpu) Require(component.RenderStatistics.activeSubmissions == 4, name + ": four cards draw once each, not " + component.RenderStatistics.activeSubmissions + " times.");
                Released(component);
            }
            finally
            {
                camera.targetTexture = null;
                component.Stop();
                Object.DestroyImmediate(owner);
                Object.DestroyImmediate(pixels);
                Object.DestroyImmediate(target);
                Object.DestroyImmediate(package);
                Object.DestroyImmediate(bindings);
            }
        }

        // #439: the native copy of the animation goes with the play, not when the garbage collector runs some day.
        private static void Released(LiberaFxEffect component)
        {
            var root = typeof(LiberaFxEffect).GetField("rootDefinition", BindingFlags.NonPublic | BindingFlags.Instance);
            for (var play = 1; play <= 10; ++play)
            {
                if (play > 1) Require(component.Play() == NativeResult.Ok, "Play " + play + ": " + component.LastError);
                var description = ((LiberaFxPreparedScope)root.GetValue(component)).procedural;
                var animations = Array.FindAll(description.resources, resource => resource.kind == "VertexAnimation");
                Require(animations.Length > 0 && Array.TrueForAll(animations, resource => resource.animation != IntPtr.Zero), "Play " + play + " has no Vertex Animation.");
                if (play % 2 == 0) Require(component.Restart() == NativeResult.Ok, "Restart: " + component.LastError);
                else component.Stop();
                Require(Array.TrueForAll(animations, resource => resource.animation == IntPtr.Zero), "The native copy of play " + play + " outlives it.");
                var released = false;
                try { _ = description.Handle; }
                catch (ObjectDisposedException) { released = true; }
                Require(released, "The description of play " + play + " outlives it.");
                component.Stop();
            }
        }

        private static void Boxes(string name, Camera camera, Texture2D pixels, int frame, float[] places)
        {
            var names = new[] { "with the effect's time", "of the particle", "with a wired place", "without a loop" };
            for (var index = 0; index < 4; ++index)
            {
                var reach = 0.49f + 0.75f * Mathf.Max(places[index], 0);
                foreach (var corner in new[] { new Vector3(1, 1, 0), new Vector3(-1, 1, 0), new Vector3(1, -1, 0), new Vector3(-1, -1, 0) })
                    foreach (var (distance, wanted) in new[] { (reach - 0.07f, places[index] >= 0), (reach + 0.07f, false) })
                    {
                        var at = camera.WorldToScreenPoint(new Vector3(-4.5f + 3 * index, 0, 0) + corner * distance);
                        var shown = pixels.GetPixel((int)at.x, (int)at.y).grayscale > 0.1f;
                        Require(shown == wanted, $"{name}: at {frame / 30f:0.00} s the box {names[index]} is {(shown ? "drawn" : "missing")} {distance:0.00} m from its middle, corner {corner}.");
                    }
            }
        }

        private static void Render(Camera camera, RenderTexture target, Texture2D pixels)
        {
            var previous = RenderTexture.active;
            if (GraphicsSettings.currentRenderPipeline != null)
            {
                var request = new RenderPipeline.StandardRequest { destination = target };
                Require(RenderPipeline.SupportsRenderRequest(camera, request), "The pipeline does not take a standard render request.");
                RenderPipeline.SubmitRenderRequest(camera, request);
            }
            else camera.Render();
            RenderTexture.active = target;
            pixels.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0);
            pixels.Apply();
            RenderTexture.active = previous;
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
