using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Draw order (#130) and bounds (#133) through real packages (docs/design/sort-order.md §2 Unity row, bounds.md §3).
    /// Fixtures: CommentImageSmokeTests --draw-order-fixtures DIR (DrawOrderTests.WriteFixtures);
    /// LIBERAFX_DRAW_ORDER_FIXTURES=DIR. Each package is one scope with two Direct Draw sprites placed by the Owner
    /// Matrix: "Near" (stack 0, red) 1 m in front of the owner and "Far" (stack 1, green) 1 m behind it;
    /// draw-order-front.lfxp is the same with Global Order 1 (blue, yellow). Only the draw order puts Far over Near.
    /// Checks: bounds / sort parsing (auto, fixed, absent, malformed) and the bounds arithmetic; then in the built-in
    /// pipeline and in URP when installed, from three cameras: one copy, two copies one behind the other (no
    /// interleaving) and the farther copy with Global Order 1 (on top). Every second pixel covered by two or more quads
    /// is compared with the quad the expected order draws last; the views must also tell that order from Unity's own
    /// distance order and from ignoring Global Order. Every issued draw's bounds must be centred on its owner shifted
    /// order x 1 mm toward the camera, contain the quad grown by its Auto padding, and carry render queue
    /// 3000 + Global Order. LIBERAFX_DRAW_ORDER_ARTIFACTS keeps the captures. Exits the Editor (0 = pass).
    /// </summary>
    public static class LiberaDrawOrderVerification
    {
        const int Width = 320, Height = 240;
        const int MinimumSampled = 40, MinimumDiscriminating = 15;
        static readonly Color[][] Colors =
        {
            new[] { new Color(1, 0, 0), new Color(0, 1, 0) },
            new[] { new Color(0, 0, 1), new Color(1, 1, 0) }
        };

        sealed class Quad
        {
            public string name;
            public int member, global;
            public Vector3 anchor, center;
            public Vector3[] corners;
            public Color color;
        }

        sealed class Copy
        {
            public string name, package;
            public Vector3 owner;
            public int global;
            public GameObject gameObject;
            public LiberaFxSpawnableComponent component;
        }

        static readonly List<string> failures = new List<string>();
        static readonly List<(LiberaFxRenderSubmission submission, Camera camera, Bounds bounds, int queue)> issued =
            new List<(LiberaFxRenderSubmission, Camera, Bounds, int)>();

        public static void Run()
        {
            Exception failure = null;
            try { Verify(); }
            catch (Exception error) { failure = error; }
            finally
            {
                LiberaFxRenderSubmission.Issued = null;
                GraphicsSettings.defaultRenderPipeline = null;
            }
            if (failure == null && failures.Count > 0)
                failure = new InvalidOperationException(failures.Count + " checks failed:\n  " + string.Join("\n  ", failures));
            if (failure != null) Debug.LogError("Draw order FAILED: " + failure);
            else Debug.Log("PASS: Unity draws each scope in its Draw Stack order from the owner's position, copies whole, Global Order in front, package bounds");
            EditorApplication.Exit(failure == null ? 0 : 1);
        }

        static void Verify()
        {
            ParseChecks();
            var directory = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_FIXTURES");
            Require(Path.IsPathRooted(directory ?? "") && Directory.Exists(directory), "Supply LIBERAFX_DRAW_ORDER_FIXTURES.");
            var packages = new Dictionary<string, byte[]>();
            foreach (var name in new[] { "draw-order", "draw-order-front" })
            {
                var path = Path.Combine(directory, name + ".lfxp");
                Require(File.Exists(path), "Missing fixture " + path);
                packages[name] = File.ReadAllBytes(path);
            }
            LiberaFxRenderSubmission.Issued = (submission, camera, bounds, queue) => issued.Add((submission, camera, bounds, queue));
            Passes(packages, "builtin");
            var urp = CreateUrp(out var note);
            if (urp == null)
            {
                Require(Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_REQUIRE_URP") != "1", "URP is required: " + note);
                Debug.LogWarning("DRAWORDER URP skipped: " + note);
                return;
            }
            GraphicsSettings.defaultRenderPipeline = urp;
            QualitySettings.renderPipeline = null;
            Passes(packages, "urp");
        }

        // ---- Parsing and arithmetic ----

        static void ParseChecks()
        {
            var groups = LiberaFxDrawSort.ReadGroups(new[]
            {
                new LiberaFxSortGroupPayload { name = "Default", globalOrder = 0 },
                new LiberaFxSortGroupPayload { name = "Front", globalOrder = 500 }
            });
            Check(groups.SequenceEqual(new[] { 0, 127 }), "Global Order clamps to -128..127: " + string.Join(",", groups));
            var absent = LiberaFxDrawSort.Read(null, new LiberaFxBoundsPayload(), groups, "absent");
            Check(absent.framebuffer && absent.order == 0 && absent.globalOrder == 0 && absent.mode == LiberaFxBoundsMode.Engine,
                "Absent target and bounds read as Framebuffer, order 0, engine bounds.");
            var auto = LiberaFxDrawSort.Read(new LiberaFxRenderTargetPayload { kind = "framebuffer", group = 1, order = 3 },
                new LiberaFxBoundsPayload { mode = "auto", padding = 0.5 }, groups, "auto");
            Check(auto.order == 3 && auto.group == 1 && auto.globalOrder == 127 && auto.mode == LiberaFxBoundsMode.Auto &&
                Mathf.Approximately(auto.padding, 0.5f), "Auto bounds and target.group / order parse.");
            var fixedSort = LiberaFxDrawSort.Read(new LiberaFxRenderTargetPayload { kind = "framebuffer" },
                new LiberaFxBoundsPayload { mode = "fixed", padding = 1, center = new[] { 0, 2.0, 0 }, extent = new[] { 5.0, 5, 5 } },
                groups, "fixed");
            Check(fixedSort.mode == LiberaFxBoundsMode.Fixed && fixedSort.center == new Vector3(0, 2, 0) &&
                fixedSort.extent == new Vector3(5, 5, 5), "Fixed bounds parse.");
            var slot = LiberaFxDrawSort.Read(new LiberaFxRenderTargetPayload { kind = "renderTexture", slot = "Distortion", order = 2 },
                null, groups, "slot");
            Check(!slot.framebuffer && slot.globalOrder == 0, "A slot draw has no Global Order and does not sort.");
            foreach (var (label, bounds) in new[]
            {
                ("unknown mode", new LiberaFxBoundsPayload { mode = "loose" }),
                ("negative padding", new LiberaFxBoundsPayload { mode = "auto", padding = -1 }),
                ("zero half size", new LiberaFxBoundsPayload { mode = "fixed", center = new double[3], extent = new[] { 1.0, 0, 1 } }),
                ("short centre", new LiberaFxBoundsPayload { mode = "fixed", center = new double[2], extent = new[] { 1.0, 1, 1 } })
            })
            {
                var rejected = false;
                try { LiberaFxDrawSort.Read(null, bounds, groups, label); }
                catch (InvalidOperationException) { rejected = true; }
                Check(rejected, "Malformed bounds are rejected: " + label);
            }
            // Fixed box in the owner's space: owner at (10, 0, 0), identity basis.
            var ownerSpace = Matrix4x4.Translate(new Vector3(10, 0, 0));
            var cameraSpace = LiberaFxDrawSort.CameraSpace(new Vector3(0, 5, -20), Matrix4x4.identity);
            var box = fixedSort.TrueBounds(new Bounds(), ownerSpace, cameraSpace);
            Check(Close(box.center, new Vector3(10, 2, 0)) && Close(box.extents, new Vector3(6, 6, 6)),
                "Fixed bounds = centre and half size + padding in the owner's space: " + box);
            var measured = new Bounds(new Vector3(1, 1, 1), new Vector3(2, 2, 2));
            Check(Close(auto.TrueBounds(measured, ownerSpace, cameraSpace).extents, new Vector3(1.5f, 1.5f, 1.5f)), "Auto bounds grow by the padding.");
            Check(absent.TrueBounds(measured, ownerSpace, cameraSpace) == measured, "Without package bounds the engine's box is kept.");
            // #128 Camera bounds: the same box at the view's position, effect axes (no owner rotation), effect units.
            var cameraSort = LiberaFxDrawSort.Read(new LiberaFxRenderTargetPayload { kind = "framebuffer" },
                new LiberaFxBoundsPayload { mode = "camera", padding = 1, center = new[] { 0, 2.0, 0 }, extent = new[] { 5.0, 3, 5 } },
                groups, "camera");
            Check(cameraSort.mode == LiberaFxBoundsMode.Camera && cameraSort.extent == new Vector3(5, 3, 5), "Camera bounds parse.");
            var rotatedOwner = Matrix4x4.TRS(new Vector3(10, 0, 0), Quaternion.Euler(0, 45, 0), Vector3.one);
            var cameraBox = cameraSort.TrueBounds(new Bounds(), rotatedOwner, cameraSpace);
            Check(Close(cameraBox.center, new Vector3(0, 7, -20)) && Close(cameraBox.extents, new Vector3(6, 4, 6)),
                "Camera bounds = centre and half size + padding at the view, world axes: " + cameraBox);
            var unitSpace = LiberaFxDrawSort.CameraSpace(new Vector3(0, 0, 0), Matrix4x4.Scale(new Vector3(100, 100, 100)));
            var unitBox = cameraSort.TrueBounds(new Bounds(), ownerSpace, unitSpace);
            Check(Close(unitBox.center, new Vector3(0, 200, 0)) && Close(unitBox.extents, new Vector3(600, 400, 600)),
                "Camera bounds convert effect metres to world units: " + unitBox);
            // Sort bounds: centred on the anchor shifted order x 1 mm toward the camera, containing the true box.
            var cameraObject = new GameObject("Draw order arithmetic camera");
            try
            {
                var camera = cameraObject.AddComponent<Camera>();
                cameraObject.transform.position = new Vector3(0, 0, -10);
                var material = new Material(Shader.Find("Hidden/Internal-Colored")) { renderQueue = 3000 };
                var sorted = auto.DrawBounds(measured, Vector3.zero, camera, material);
                Check(Close(sorted.center, new Vector3(0, 0, -0.003f)), "The sort centre is anchor + 3 x 1 mm toward the camera: " + sorted.center);
                Check(sorted.Contains(measured.min) && sorted.Contains(measured.max), "The sort bounds contain the true box.");
                var copy = auto.Prioritized(material);
                Check(copy != material && copy.renderQueue == 3127 && material.renderQueue == 3000,
                    "Global Order uses a material copy with queue 3000 + Global Order; the source is unchanged.");
                material.renderQueue = 2000;
                Check(auto.DrawBounds(measured, Vector3.zero, camera, material) == measured && auto.Prioritized(material) == material,
                    "Opaque draws ignore the order.");
                Object.DestroyImmediate(material);
            }
            finally { Object.DestroyImmediate(cameraObject); }
        }

        // ---- Packages ----

        static void Passes(Dictionary<string, byte[]> packages, string pipeline)
        {
            // Probe: which side of the owner the Near quad is on, so the cameras look from the Near side.
            var probe = Scene(packages, new[] { new Copy { name = "probe", package = "draw-order", owner = Vector3.zero } },
                new Vector3(0, 0, -10), Vector3.zero, out _);
            var quads = Quads(probe[0]);
            var axis = (quads[0].center - quads[1].center).normalized;
            Require(axis != Vector3.zero, "The probe's Near and Far quads coincide.");
            foreach (var copy in probe) copy.component.Stop();
            var right = Vector3.Cross(Vector3.up, axis).normalized;
            if (right == Vector3.zero) right = Vector3.right;
            var up = Vector3.Cross(axis, right);
            var views = new[]
            {
                ("front", axis * 10 + up * 0.3f),
                ("oblique", axis * 10 + right * 2.5f + up * 1.5f),
                ("oblique-low", axis * 10 - right * 2f - up * 1.2f)
            };
            foreach (var (viewName, offset) in views)
            {
                var target = -axis * 1.5f;
                var position = target + offset;
                var forward = (target - position).normalized;
                var side = Vector3.Cross(Vector3.up, forward).normalized;
                var behind = side * 0.45f + forward * 3f;
                Scenario(packages, pipeline, "single." + viewName, position, target,
                    new[] { new Copy { name = "A", package = "draw-order" } }, false);
                Scenario(packages, pipeline, "row." + viewName, position, target, new[]
                {
                    new Copy { name = "near", package = "draw-order" },
                    new Copy { name = "far", package = "draw-order", owner = behind }
                }, false);
                Scenario(packages, pipeline, "global-order." + viewName, position, target, new[]
                {
                    new Copy { name = "near", package = "draw-order" },
                    new Copy { name = "far", package = "draw-order-front", owner = behind, global = 1 }
                }, true);
            }
        }

        static Copy[] Scene(Dictionary<string, byte[]> packages, Copy[] copies, Vector3 position, Vector3 target, out Camera camera)
        {
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            // The sprites face Camera.main when the effect updates: the camera exists before the effects play.
            var cameraObject = new GameObject("Main Camera") { tag = "MainCamera" };
            camera = cameraObject.AddComponent<Camera>();
            camera.fieldOfView = 30;
            camera.farClipPlane = 100;
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.black;
            camera.aspect = (float)Width / Height;
            cameraObject.transform.position = position;
            cameraObject.transform.LookAt(target);
            foreach (var copy in copies)
            {
                var asset = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
                asset.SetPackageBytes(packages[copy.package]);
                copy.gameObject = new GameObject("Draw order " + copy.name);
                copy.gameObject.transform.position = copy.owner;
                copy.gameObject.SetActive(false);
                copy.component = copy.gameObject.AddComponent<LiberaFxSpawnableComponent>();
                // Manual preview time: each advance publishes the Owner Matrix (the fixtures place their sprites by it).
                Require(copy.component.ConfigureForSession(asset, null, true) == NativeResult.Ok, copy.name + ": configuration failed.");
                copy.gameObject.SetActive(true);
                Require(copy.component.Play() == NativeResult.Ok, copy.name + " (" + copy.package + ") does not play: " + copy.component.LastError);
                for (var frame = 1; frame <= 3; ++frame)
                    Require(copy.component.AdvancePreview(frame / 60d) == NativeResult.Ok, copy.name + ": advance failed: " + copy.component.LastError);
            }
            return copies;
        }

        // The copy's two sprites from their uploaded instance rows (world corners), Near first.
        static Quad[] Quads(Copy copy)
        {
            var renderers = copy.component.RootRenderScopeForDiagnostics?.CpuRenderersForDiagnostics;
            Require(renderers != null && renderers.Count == 2, copy.name + ": expected two CPU sprite renderers.");
            var result = new Quad[2];
            foreach (var renderer in renderers)
            {
                renderer.ReadInstancesForDiagnostics(out var rows, out _);
                Require(rows.Length >= 4, copy.name + ": a sprite has no instance.");
                var world = Matrix4x4.identity;
                for (var row = 0; row < 3; ++row) world.SetRow(row, rows[row]);
                var member = renderer.Sort.order;
                Require(member == 0 || member == 1, copy.name + ": unexpected stack position " + member);
                result[member] = new Quad
                {
                    name = copy.name + (member == 0 ? ".near" : ".far"), member = member, global = renderer.Sort.globalOrder,
                    anchor = copy.gameObject.transform.position, center = world.MultiplyPoint3x4(Vector3.zero),
                    corners = new[] { new Vector3(-.5f, -.5f), new Vector3(.5f, -.5f), new Vector3(.5f, .5f), new Vector3(-.5f, .5f) }
                        .Select(corner => world.MultiplyPoint3x4(corner)).ToArray(),
                    color = Colors[copy.package == "draw-order" ? 0 : 1][member]
                };
                Check(renderer.Sort.globalOrder == copy.global, copy.name + ": Global Order " + renderer.Sort.globalOrder + ", expected " + copy.global);
                Check(renderer.Sort.mode == LiberaFxBoundsMode.Auto && Mathf.Approximately(renderer.Sort.padding, 0.5f),
                    copy.name + ": the Direct Draw sprite's package bounds are Auto with 0.5 m padding.");
            }
            return result;
        }

        static void Scenario(Dictionary<string, byte[]> packages, string pipeline, string name, Vector3 position, Vector3 target,
            Copy[] copies, bool global)
        {
            var label = pipeline + "." + name;
            Scene(packages, copies, position, target, out var camera);
            try
            {
                var quads = copies.SelectMany(Quads).ToList();
                issued.Clear();
                var image = Capture(camera);
                IssuedChecks(label, camera, copies, quads);
                var order = Contract(quads, camera, true);
                var alternatives = new Dictionary<string, List<Quad>>
                {
                    ["distance"] = quads.OrderByDescending(quad => Vector3.Distance(camera.transform.position, quad.center)).ToList()
                };
                if (global) alternatives["no-global"] = Contract(quads, camera, false);
                var discriminating = alternatives.Keys.ToDictionary(key => key, _ => 0);
                int sampled = 0, mismatched = 0;
                var first = "";
                for (var y = 1; y < Height; y += 2)
                for (var x = 1; x < Width; x += 2)
                {
                    var pixel = new Vector2(x + 0.5f, y + 0.5f);
                    var covered = new HashSet<string>();
                    var skip = false;
                    foreach (var quad in quads)
                    {
                        var coverage = Coverage(camera, quad, pixel);
                        if (coverage < 0) { skip = true; break; }
                        if (coverage == 1) covered.Add(quad.name);
                    }
                    if (skip || covered.Count < 2) continue;
                    sampled++;
                    var expected = Top(order, covered);
                    var actual = image.GetPixel(x, y);
                    if (!Matches(actual, expected))
                    {
                        mismatched++;
                        if (first.Length == 0) first = $"({x},{y}) actual {actual} expected {expected} covered {string.Join("+", covered)}";
                    }
                    foreach (var key in alternatives.Keys.ToList())
                        if (Top(alternatives[key], covered) != expected) discriminating[key]++;
                }
                var artifacts = Environment.GetEnvironmentVariable("LIBERAFX_DRAW_ORDER_ARTIFACTS");
                if (!string.IsNullOrEmpty(artifacts))
                {
                    Directory.CreateDirectory(artifacts);
                    File.WriteAllBytes(Path.Combine(artifacts, label + ".png"), image.EncodeToPNG());
                }
                Debug.Log("DRAWORDER " + label + ": order " + string.Join(" ", order.Select(q => q.name + "@" + q.center.ToString("F2"))) + " sampled " + sampled +
                    " mismatched " + mismatched + " discriminating " + string.Join(", ", discriminating.Select(p => p.Key + "=" + p.Value)));
                Check(sampled >= MinimumSampled && mismatched <= sampled / 100,
                    label + ": " + mismatched + " of " + sampled + " pixels differ from the Draw Stack order; first " + first);
                foreach (var pair in discriminating)
                    Check(pair.Value >= MinimumDiscriminating, label + ": only " + pair.Value + " pixels tell the order from " + pair.Key);
                Object.DestroyImmediate(image);
            }
            finally
            {
                foreach (var copy in copies) if (copy.component) copy.component.Stop();
            }
        }

        // Every issued draw of the copies: anchored at its owner, shifted order x 1 mm toward the camera, containing its
        // quad grown by the Auto padding, render queue 3000 + Global Order.
        static void IssuedChecks(string label, Camera camera, Copy[] copies, List<Quad> quads)
        {
            var draws = issued.Where(item => item.camera == camera).ToList();
            Check(draws.Count == quads.Count, label + ": " + draws.Count + " draws issued, expected " + quads.Count);
            foreach (var (submission, _, bounds, queue) in draws)
            {
                var copy = copies.FirstOrDefault(item => submission.owner && submission.owner.IsChildOf(item.gameObject.transform));
                if (copy == null) { Check(false, label + ": a draw outside the copies"); continue; }
                var sort = submission.sort;
                var quad = quads.Single(item => item.name == copy.name + (sort.order == 0 ? ".near" : ".far"));
                var anchor = copy.gameObject.transform.position;
                var expectedCenter = anchor + (camera.transform.position - anchor).normalized * (sort.order * LiberaFxDrawSort.Epsilon);
                Check(Close(bounds.center, expectedCenter), label + " " + quad.name + ": bounds centre " + bounds.center.ToString("F4") +
                    ", expected " + expectedCenter.ToString("F4"));
                foreach (var corner in quad.corners)
                    for (var axis = 0; axis < 3; ++axis)
                        Check(bounds.min[axis] <= corner[axis] - 0.5f + 1e-3f && bounds.max[axis] >= corner[axis] + 0.5f - 1e-3f,
                            label + " " + quad.name + ": bounds " + bounds + " do not contain the quad grown by its padding");
                Check(queue == (copy.global == 0 ? submission.material.renderQueue : 3000 + copy.global),
                    label + " " + quad.name + ": render queue " + queue + " (material " + submission.material.renderQueue + ")");
            }
        }

        // Global Order ascending, then anchor distance far to near, then the stack order (sort-order.md §2).
        static List<Quad> Contract(List<Quad> quads, Camera camera, bool useGlobal)
        {
            var eye = camera.transform.position;
            return quads.OrderBy(quad => useGlobal ? quad.global : 0)
                .ThenByDescending(quad => Math.Round(Vector3.Distance(eye, quad.anchor), 4))
                .ThenBy(quad => quad.member).ToList();
        }

        static Color Top(List<Quad> order, HashSet<string> covered)
        {
            var color = Color.black;
            foreach (var quad in order) if (covered.Contains(quad.name)) color = quad.color;
            return color;
        }

        static bool Matches(Color actual, Color expected) =>
            Mathf.Abs(actual.r - expected.r) < .25f && Mathf.Abs(actual.g - expected.g) < .25f && Mathf.Abs(actual.b - expected.b) < .25f;

        // 1 inside, 0 outside, -1 within 2 px of an edge (pixel coordinates from the bottom left, as ReadPixels).
        static int Coverage(Camera camera, Quad quad, Vector2 pixel)
        {
            // Viewport, not screen: the camera has no target texture here and the batch-mode screen differs.
            var corners = quad.corners.Select(corner =>
            {
                var viewport = camera.WorldToViewportPoint(corner);
                return new Vector2(viewport.x * Width, viewport.y * Height);
            }).ToArray();
            float area = 0;
            for (var i = 0; i < 4; ++i) area += Cross(corners[i], corners[(i + 1) % 4]);
            var sign = area > 0 ? 1f : -1f;
            var nearest = float.PositiveInfinity;
            for (var i = 0; i < 4; ++i)
            {
                var a = corners[i];
                var edge = corners[(i + 1) % 4] - a;
                if (edge.magnitude < 0.001f) return -1;
                nearest = Mathf.Min(nearest, sign * Cross(edge, pixel - a) / edge.magnitude);
            }
            return nearest >= 2 ? 1 : nearest <= -2 ? 0 : -1;
        }

        static float Cross(Vector2 a, Vector2 b) => a.x * b.y - a.y * b.x;

        static Texture2D Capture(Camera camera)
        {
            var target = new RenderTexture(Width, Height, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 };
            var image = new Texture2D(Width, Height, TextureFormat.RGBA32, false);
            var previous = RenderTexture.active;
            try
            {
                camera.aspect = (float)Width / Height;
                if (GraphicsSettings.currentRenderPipeline != null)
                {
                    var request = new RenderPipeline.StandardRequest { destination = target };
                    Require(RenderPipeline.SupportsRenderRequest(camera, request), "The pipeline does not take a standard render request.");
                    RenderPipeline.SubmitRenderRequest(camera, request);
                }
                else
                {
                    camera.targetTexture = target;
                    camera.Render();
                    camera.targetTexture = null;
                }
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                image.Apply();
                return image;
            }
            finally
            {
                RenderTexture.active = previous;
                target.Release();
                Object.DestroyImmediate(target);
            }
        }

        // URP through reflection: the Editor assembly does not reference URP (as LiberaSortOrderVerification).
        static RenderPipelineAsset CreateUrp(out string note)
        {
            note = "";
            var type = Type.GetType("UnityEngine.Rendering.Universal.UniversalRenderPipelineAsset, Unity.RenderPipelines.Universal.Runtime");
            var data = Type.GetType("UnityEngine.Rendering.Universal.ScriptableRendererData, Unity.RenderPipelines.Universal.Runtime");
            if (type == null || data == null) { note = "com.unity.render-pipelines.universal is not installed"; return null; }
            var create = type.GetMethod("Create", BindingFlags.Public | BindingFlags.Static, null, new[] { data }, null);
            if (create == null) { note = "UniversalRenderPipelineAsset.Create(ScriptableRendererData) not found"; return null; }
            var asset = (RenderPipelineAsset)create.Invoke(null, new object[] { null });
            foreach (var (name, value) in new (string, object)[] { ("msaaSampleCount", 1), ("supportsHDR", false), ("renderScale", 1f) })
            {
                try { type.GetProperty(name)?.SetValue(asset, value); }
                catch (Exception error) { note += name + ": " + error.GetBaseException().Message + "; "; }
            }
            return asset;
        }

        static bool Close(Vector3 a, Vector3 b) => (a - b).magnitude < 1e-4f;

        static void Check(bool condition, string message)
        {
            if (!condition) failures.Add(message);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
