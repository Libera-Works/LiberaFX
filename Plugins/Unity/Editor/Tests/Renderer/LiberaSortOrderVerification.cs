using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.Rendering;
using Object = UnityEngine.Object;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// Draw order spike (#130, docs/design/sort-order.md §2 and §5). Two-member "effects" (smoke = red, sparks =
    /// green, alpha 0.6; sparks 5 cm BEHIND the smoke) are drawn the way Libera's CPU sprite path draws: per camera
    /// from Camera.onPreCull (built-in) or RenderPipelineManager.beginCameraRendering (SRP) with
    /// Graphics.DrawMeshInstancedProcedural (built-in) or Graphics.RenderMeshPrimitives (SRP) and explicit world
    /// bounds. Every image is read back and each pixel is compared with the colour that alpha blending gives for
    /// four draw orders: intended (groups by Global Order, then by anchor distance; members in authored order),
    /// true-depth (every quad by its own centre), interleaved (member index before distance) and ignore-global.
    /// Mechanisms: the proposal (bounds centre = anchor + i*eps toward the camera, extents padded, per camera),
    /// controls (true bounds, renderQueue per member, sortingOrder per member) and Renderer alternatives
    /// (Renderer.bounds fixed or set per camera, SortingGroup). Runs the built-in pipeline, then URP when the
    /// package is installed (LIBERAFX_SORT_ORDER_REQUIRE_URP=1 makes a missing URP a failure). Images and
    /// summary.txt go to LIBERAFX_SORT_ORDER_ARTIFACTS when set. Enters Play Mode and exits the Editor itself.
    /// Exit 0 when every row marked required passes and the controls discriminate.
    /// </summary>
    [InitializeOnLoad]
    public static class LiberaSortOrderVerification
    {
        const string Key = "LiberaSortOrderVerification.Active";
        const int Size = 256;
        const float Epsilon = 0.001f;
        const float Alpha = 0.6f;
        const float SparksBehind = 0.05f;
        const float Tolerance = 0.04f;
        const float MismatchLimit = 0.003f;
        static readonly string[] OrderNames = { "intended", "true-depth", "interleaved", "ignore-global" };

        enum Mech
        {
            TrueBounds, SharedDistance, SharedDistanceFixedDir, QueuePerMember, WrongBounds,
            RendererBoundsFixed, RendererBoundsPerCamera, SortingGroup, SortingOrderPerMember, RendererWrongBounds
        }

        enum GlobalVia { RenderQueue, RendererPriority, SortingOrder }

        sealed class Member { public Vector3 center; public float size; public Vector4 color; }
        sealed class Copy { public string name; public Vector3 anchor; public Member[] members; public int globalOrder; }

        sealed class View
        {
            public string name;
            public Vector3 position, target;
            public bool ortho;
            public float fov = 30, orthoSize = 1.4f, near = 0.1f, far = 200;
        }

        sealed class Scenario
        {
            public string check, layout;
            public Mech mech;
            public GlobalVia global;
            public Copy[] copies;
            public View[] views;
            public bool expectEmpty, required, control;
            public string Name => check + "/" + layout + "/" + mech + (global == GlobalVia.RendererPriority ? "+RendererPriority" : "");
        }

        sealed class GraphicsDraw
        {
            public Copy copy;
            public int index;
            public Material material;
            public MaterialPropertyBlock block;
            public bool renderParams;
            public int priority;
        }

        sealed class Live
        {
            public Scenario scenario;
            public readonly List<Camera> cameras = new List<Camera>();
            public readonly List<RenderTexture> targets = new List<RenderTexture>();
            public readonly List<GameObject> objects = new List<GameObject>();
            public readonly List<GraphicsDraw> draws = new List<GraphicsDraw>();
            public readonly List<(Renderer renderer, Copy copy, int index)> renderers = new List<(Renderer, Copy, int)>();
        }

        sealed class Row
        {
            public string pipeline, active, check, layout, view, mechanism, verdict, detail;
            public bool pass, required, control;
        }

        static readonly List<object> steps = new List<object>();
        static readonly List<Row> rows = new List<Row>();
        static readonly Dictionary<int, Material> materials = new Dictionary<int, Material>();
        static Live live;
        static Mesh quad;
        static Shader shader;
        static string pipeline = "builtin";
        static int step, after;
        static double deadline;
        static RenderPipelineAsset urp;
        static string urpNote = "";

        static LiberaSortOrderVerification() => EditorApplication.playModeStateChanged += Changed;

        public static void RunSpike()
        {
            try
            {
                EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
                SessionState.SetBool(Key, true);
                EditorSettings.enterPlayModeOptionsEnabled = false;
                EditorApplication.delayCall += () => EditorApplication.isPlaying = true;
            }
            catch (Exception error) { Finish(error); }
        }

        static string Artifacts => Environment.GetEnvironmentVariable("LIBERAFX_SORT_ORDER_ARTIFACTS") ?? "";

        static void Changed(PlayModeStateChange state)
        {
            if (!SessionState.GetBool(Key, false) || state != PlayModeStateChange.EnteredPlayMode) return;
            try
            {
                Time.captureDeltaTime = 1f / 60;
                shader = Shader.Find("Hidden/LiberaFx/Verification/SortOrder");
                Require(shader != null, "Shader Hidden/LiberaFx/Verification/SortOrder is imported");
                quad = new Mesh { name = "Sort order quad", hideFlags = HideFlags.DontSave };
                quad.vertices = new[] { new Vector3(-.5f, -.5f, 0), new Vector3(.5f, -.5f, 0), new Vector3(.5f, .5f, 0), new Vector3(-.5f, .5f, 0) };
                quad.triangles = new[] { 0, 1, 2, 0, 2, 3 };
                quad.RecalculateBounds();
                Camera.onPreCull += OnPreCull;
                RenderPipelineManager.beginCameraRendering += OnBeginCamera;
                var scenarios = BuildScenarios();
                steps.Add("builtin");
                steps.AddRange(scenarios);
                urp = CreateUrp(out urpNote);
                if (urp != null)
                {
                    steps.Add("urp");
                    steps.AddRange(scenarios);
                }
                else
                {
                    Require(Environment.GetEnvironmentVariable("LIBERAFX_SORT_ORDER_REQUIRE_URP") != "1", "URP is required: " + urpNote);
                    Debug.LogWarning("SORTSPIKE URP skipped: " + urpNote);
                }
                deadline = EditorApplication.timeSinceStartup + 1500;
                step = 0;
                after = Time.frameCount + 2;
                EditorApplication.update += Tick;
            }
            catch (Exception error) { Finish(error); }
        }

        // URP through reflection: the Editor assembly does not reference URP.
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
            note += "URP " + type.Assembly.GetName().Version;
            return asset;
        }

        // ---- Scenarios ----

        static Copy MakeCopy(string name, Vector3 anchor, int global = 0, Vector3 geometryOffset = default)
        {
            var g = anchor + geometryOffset;
            return new Copy
            {
                name = name, anchor = anchor, globalOrder = global,
                members = new[]
                {
                    new Member { center = g, size = 1f, color = new Vector4(1, 0, 0, Alpha) },
                    new Member { center = g + new Vector3(0, 0, SparksBehind), size = 0.5f, color = new Vector4(0, 1, 0, Alpha) }
                }
            };
        }

        static View At(string name, Vector3 target, Vector3 offset, bool ortho = false) =>
            new View { name = name, position = target + offset, target = target, ortho = ortho };

        static View[] StandardViews(Vector3 t, params string[] names)
        {
            var all = new Dictionary<string, View>
            {
                ["front"] = At("front", t, new Vector3(0, 0.5f, -6)),
                ["oblique"] = At("oblique", t, new Vector3(4, 3, -5)),
                ["side"] = At("side", t, new Vector3(-4.5f, 0.5f, -3.5f)),
                ["behind"] = At("behind", t, new Vector3(1, 1, 6)),
                ["ortho"] = At("ortho", t, new Vector3(2, 2, -6), true),
            };
            return names.Select(n => all[n]).ToArray();
        }

        static List<Scenario> BuildScenarios()
        {
            var list = new List<Scenario>();
            void Add(string check, string layout, Func<Copy[]> copies, View[] views, Mech mech, GlobalVia global,
                bool required = false, bool control = false, bool expectEmpty = false)
            {
                // One view per scenario, except check 5 (all views of one scenario render in the same frame).
                var groups = check.StartsWith("5") ? new[] { views } : views.Select(v => new[] { v }).ToArray();
                foreach (var g in groups)
                    list.Add(new Scenario
                    {
                        check = check, layout = layout, copies = copies(), views = g, mech = mech, global = global,
                        required = required, control = control, expectEmpty = expectEmpty
                    });
            }

            Copy[] L1() => new[] { MakeCopy("A", Vector3.zero) };
            Copy[] Side() => new[] { MakeCopy("A", new Vector3(-0.7f, 0, 0)), MakeCopy("B", new Vector3(0.7f, 0, 0.3f)) };
            Copy[] L2() => new[] { MakeCopy("A", Vector3.zero), MakeCopy("B", new Vector3(0.45f, 0.2f, 2.5f)) };
            Copy[] L3() => new[] { MakeCopy("A", Vector3.zero), MakeCopy("B", new Vector3(0.45f, 0.2f, 2.5f), 1) };
            var mid = new Vector3(0.2f, 0.1f, 1.2f);
            var rendererGlobal = GlobalVia.SortingOrder;

            // 1: each copy keeps smoke behind sparks.
            foreach (var (layout, copies, views) in new[]
            {
                ("single", (Func<Copy[]>)L1, StandardViews(Vector3.zero, "front", "oblique", "side", "behind", "ortho")),
                ("side-by-side", (Func<Copy[]>)Side, StandardViews(new Vector3(0, 0, 0.15f), "front", "oblique"))
            })
            {
                Add("1-local", layout, copies, views, Mech.TrueBounds, GlobalVia.RenderQueue, control: true);
                Add("1-local", layout, copies, views, Mech.SharedDistance, GlobalVia.RenderQueue, required: true);
                Add("1-local", layout, copies, views, Mech.RendererBoundsFixed, rendererGlobal);
                Add("1-local", layout, copies, views, Mech.RendererBoundsPerCamera, rendererGlobal);
                Add("1-local", layout, copies, views, Mech.SortingGroup, rendererGlobal);
            }

            // 2: two copies one behind the other do not interleave.
            var v2 = StandardViews(mid, "front", "oblique", "behind", "ortho");
            Add("2-no-interleave", "behind-each-other", L2, v2, Mech.TrueBounds, GlobalVia.RenderQueue, control: true);
            Add("2-no-interleave", "behind-each-other", L2, v2, Mech.QueuePerMember, GlobalVia.RenderQueue, control: true);
            Add("2-no-interleave", "behind-each-other", L2, v2, Mech.SharedDistance, GlobalVia.RenderQueue, required: true);
            Add("2-no-interleave", "behind-each-other", L2, v2, Mech.RendererBoundsFixed, rendererGlobal);
            Add("2-no-interleave", "behind-each-other", L2, v2, Mech.RendererBoundsPerCamera, rendererGlobal);
            Add("2-no-interleave", "behind-each-other", L2, v2, Mech.SortingGroup, rendererGlobal);
            Add("2-no-interleave", "behind-each-other", L2, v2, Mech.SortingOrderPerMember, rendererGlobal, control: true);

            // 3: Global Order puts the far copy (Global Order 1) in front.
            var v3 = StandardViews(mid, "front", "oblique");
            Add("3-global", "far-copy-order-1", L3, v3, Mech.SharedDistance, GlobalVia.RenderQueue, required: true);
            Add("3-global", "far-copy-order-1", L3, v3, Mech.SharedDistance, GlobalVia.RendererPriority);
            Add("3-global", "far-copy-order-1", L3, v3, Mech.RendererBoundsFixed, rendererGlobal);
            Add("3-global", "far-copy-order-1", L3, v3, Mech.SortingGroup, rendererGlobal);

            // 4: culling. The frustum half width at the anchors is about 1.6 m.
            var v4 = StandardViews(Vector3.zero, "front");
            Copy[] E1() => new[] { MakeCopy("A", new Vector3(1.75f, 0, 0)) };
            Copy[] E2() => new[] { MakeCopy("A", new Vector3(2.8f, 0, 0), 0, new Vector3(-1.2f, 0, 0)) };
            foreach (var (layout, copies) in new[] { ("anchor-at-edge", (Func<Copy[]>)E1), ("anchor-outside", (Func<Copy[]>)E2) })
            {
                Add("4-culling", layout, copies, v4, Mech.SharedDistance, GlobalVia.RenderQueue, required: true);
                Add("4-culling", layout, copies, v4, Mech.RendererBoundsFixed, rendererGlobal);
                Add("4-culling", layout, copies, v4, Mech.SortingGroup, rendererGlobal);
            }
            Add("4-culling", "bounds-behind-camera", L1, v4, Mech.WrongBounds, GlobalVia.RenderQueue, required: true, expectEmpty: true);
            Add("4-culling", "bounds-behind-camera", L1, v4, Mech.RendererWrongBounds, rendererGlobal, expectEmpty: true);

            // 5: two cameras on opposite sides render in the same frame.
            var v5 = new[] { At("cam1-front", mid, new Vector3(0, 0.5f, -6)), At("cam2-behind", mid, new Vector3(2.5f, 1.5f, 7)) };
            Add("5-two-cameras", "behind-each-other", L2, v5, Mech.SharedDistance, GlobalVia.RenderQueue, required: true);
            Add("5-two-cameras", "behind-each-other", L2, v5, Mech.SharedDistanceFixedDir, GlobalVia.RenderQueue);
            Add("5-two-cameras", "behind-each-other", L2, v5, Mech.RendererBoundsFixed, rendererGlobal);
            Add("5-two-cameras", "behind-each-other", L2, v5, Mech.RendererBoundsPerCamera, rendererGlobal);
            Add("5-two-cameras", "behind-each-other", L2, v5, Mech.SortingGroup, rendererGlobal);

            // Precision: eps = 1 mm at 1 km and 10 km from the camera.
            foreach (var distance in new[] { 1000f, 10000f })
            {
                var anchor = new Vector3(0, 0, distance);
                var view = new View
                {
                    name = "far" + distance, position = Vector3.zero, target = anchor, near = 1, far = distance * 2,
                    fov = 2 * Mathf.Atan(1.2f / distance) * Mathf.Rad2Deg
                };
                Add("6-precision", "single-at-" + distance + "m", () => new[] { MakeCopy("A", anchor) }, new[] { view },
                    Mech.SharedDistance, GlobalVia.RenderQueue, required: true);
            }
            return list;
        }

        // ---- Setup, drawing, teardown ----

        static Material MaterialFor(int queue)
        {
            if (!materials.TryGetValue(queue, out var material))
            {
                material = new Material(shader) { renderQueue = queue, hideFlags = HideFlags.DontSave };
                materials[queue] = material;
            }
            return material;
        }

        static Bounds Geometry(Member m) => new Bounds(m.center, new Vector3(m.size, m.size, 0.001f));

        static Vector3 Toward(Camera camera, Vector3 anchor) =>
            camera.orthographic ? -camera.transform.forward : (camera.transform.position - anchor).normalized;

        // The proposal: centre = anchor + i * eps toward the camera; extents padded so the true quad stays inside.
        static Bounds SortBounds(Copy copy, int index, Vector3 toward)
        {
            var center = copy.anchor + toward * (index * Epsilon);
            var g = Geometry(copy.members[index]);
            var extents = Vector3.Max(Abs(g.max - center), Abs(g.min - center));
            return new Bounds(center, extents * 2);
        }

        static Bounds BehindCamera(Camera camera) =>
            new Bounds(camera.transform.position - camera.transform.forward * 30, Vector3.one);

        static Vector3 Abs(Vector3 v) => new Vector3(Mathf.Abs(v.x), Mathf.Abs(v.y), Mathf.Abs(v.z));

        static bool UsesRenderers(Mech m) => m >= Mech.RendererBoundsFixed;

        static void Setup(Scenario s)
        {
            live = new Live { scenario = s };
            foreach (var view in s.views)
            {
                var camera = new GameObject("Camera " + view.name).AddComponent<Camera>();
                camera.transform.position = view.position;
                camera.transform.LookAt(view.target, Vector3.up);
                camera.orthographic = view.ortho;
                camera.orthographicSize = view.orthoSize;
                camera.fieldOfView = view.fov;
                camera.nearClipPlane = view.near;
                camera.farClipPlane = view.far;
                camera.clearFlags = CameraClearFlags.SolidColor;
                camera.backgroundColor = new Color(0, 0, 0, 0);
                camera.allowMSAA = false;
                camera.allowHDR = false;
                var target = new RenderTexture(Size, Size, 24, RenderTextureFormat.ARGB32, RenderTextureReadWrite.Linear);
                target.Create();
                camera.targetTexture = target;
                live.cameras.Add(camera);
                live.targets.Add(target);
                live.objects.Add(camera.gameObject);
            }
            var first = live.cameras[0];
            foreach (var copy in s.copies)
            {
                GameObject group = null;
                if (s.mech == Mech.SortingGroup)
                {
                    group = new GameObject("Group " + copy.name);
                    group.transform.position = copy.anchor;
                    var sorting = group.AddComponent<SortingGroup>();
                    sorting.sortingOrder = copy.globalOrder;
                    live.objects.Add(group);
                }
                for (var i = 0; i < copy.members.Length; ++i)
                {
                    var m = copy.members[i];
                    var block = new MaterialPropertyBlock();
                    block.SetVector("_Color", m.color);
                    if (!UsesRenderers(s.mech))
                    {
                        block.SetVector("_Center", m.center);
                        block.SetVector("_Right", new Vector3(m.size / 2, 0, 0));
                        block.SetVector("_Up", new Vector3(0, m.size / 2, 0));
                        block.SetFloat("_UseObject", 0);
                        var queue = 3000 + (s.global == GlobalVia.RenderQueue ? copy.globalOrder * 10 : 0) + (s.mech == Mech.QueuePerMember ? i : 0);
                        live.draws.Add(new GraphicsDraw
                        {
                            copy = copy, index = i, material = MaterialFor(queue), block = block,
                            renderParams = s.global == GlobalVia.RendererPriority,
                            priority = s.global == GlobalVia.RendererPriority ? copy.globalOrder : 0
                        });
                        continue;
                    }
                    block.SetFloat("_UseObject", 1);
                    var go = new GameObject(copy.name + " member " + i);
                    if (group != null) go.transform.SetParent(group.transform, false);
                    else live.objects.Add(go);
                    go.transform.position = m.center;
                    go.transform.localScale = new Vector3(m.size, m.size, 1);
                    go.AddComponent<MeshFilter>().sharedMesh = quad;
                    var renderer = go.AddComponent<MeshRenderer>();
                    renderer.sharedMaterial = MaterialFor(3000);
                    renderer.SetPropertyBlock(block);
                    renderer.shadowCastingMode = ShadowCastingMode.Off;
                    renderer.receiveShadows = false;
                    renderer.lightProbeUsage = LightProbeUsage.Off;
                    renderer.reflectionProbeUsage = ReflectionProbeUsage.Off;
                    switch (s.mech)
                    {
                        case Mech.RendererBoundsFixed:
                            renderer.bounds = SortBounds(copy, i, Toward(first, copy.anchor));
                            renderer.sortingOrder = copy.globalOrder;
                            break;
                        case Mech.RendererBoundsPerCamera:
                            renderer.sortingOrder = copy.globalOrder;
                            break;
                        case Mech.SortingGroup:
                            renderer.sortingOrder = i;
                            break;
                        case Mech.SortingOrderPerMember:
                            renderer.sortingOrder = copy.globalOrder * 100 + i;
                            break;
                        case Mech.RendererWrongBounds:
                            renderer.bounds = BehindCamera(first);
                            break;
                    }
                    live.renderers.Add((renderer, copy, i));
                }
            }
        }

        static void OnPreCull(Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline == null) DrawFor(camera);
        }

        static void OnBeginCamera(ScriptableRenderContext context, Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline != null) DrawFor(camera);
        }

        // Same hook and calls as LiberaFxRenderSubmission.DrawForCamera: per camera, explicit world bounds.
        static void DrawFor(Camera camera)
        {
            if (live == null || !live.cameras.Contains(camera)) return;
            var s = live.scenario;
            if (s.mech == Mech.RendererBoundsPerCamera)
                foreach (var (renderer, copy, index) in live.renderers)
                    renderer.bounds = SortBounds(copy, index, Toward(camera, copy.anchor));
            var srp = GraphicsSettings.currentRenderPipeline != null;
            foreach (var d in live.draws)
            {
                Bounds bounds;
                switch (s.mech)
                {
                    case Mech.SharedDistance: bounds = SortBounds(d.copy, d.index, Toward(camera, d.copy.anchor)); break;
                    case Mech.SharedDistanceFixedDir: bounds = SortBounds(d.copy, d.index, Toward(live.cameras[0], d.copy.anchor)); break;
                    case Mech.WrongBounds: bounds = BehindCamera(camera); break;
                    default: bounds = Geometry(d.copy.members[d.index]); break;
                }
                if (srp || d.renderParams)
                {
                    var parameters = new RenderParams(d.material)
                    {
                        matProps = d.block, camera = camera, worldBounds = bounds, layer = 0, renderingLayerMask = 1,
                        shadowCastingMode = ShadowCastingMode.Off, receiveShadows = false,
                        lightProbeUsage = LightProbeUsage.Off, reflectionProbeUsage = ReflectionProbeUsage.Off,
                        rendererPriority = d.priority
                    };
                    Graphics.RenderMeshPrimitives(parameters, quad, 0, 1);
                }
                else
                    Graphics.DrawMeshInstancedProcedural(quad, 0, d.material, bounds, 1, d.block, ShadowCastingMode.Off, false, 0,
                        camera, LightProbeUsage.Off);
            }
        }

        static void Teardown()
        {
            if (live == null) return;
            foreach (var camera in live.cameras) if (camera) camera.targetTexture = null;
            foreach (var target in live.targets) { target.Release(); Object.Destroy(target); }
            foreach (var go in live.objects) if (go) Object.Destroy(go);
            live = null;
        }

        // ---- Evaluation ----

        sealed class QuadInfo { public Vector3 center; public float half; public Vector4 color; }

        static void Evaluate()
        {
            var s = live.scenario;
            var quads = new List<QuadInfo>();
            var copyOf = new List<int>();
            var memberOf = new List<int>();
            for (var c = 0; c < s.copies.Length; ++c)
                for (var i = 0; i < s.copies[c].members.Length; ++i)
                {
                    var m = s.copies[c].members[i];
                    quads.Add(new QuadInfo { center = m.center, half = m.size / 2, color = m.color });
                    copyOf.Add(c);
                    memberOf.Add(i);
                }
            for (var v = 0; v < live.cameras.Count; ++v)
            {
                var camera = live.cameras[v];
                var view = s.views[v];
                var image = Read(live.targets[v]);
                var pixels = image.GetPixels32();
                Save(image, s, view);
                Object.Destroy(image);
                float Dist(Vector3 p) => camera.orthographic
                    ? Vector3.Dot(p - camera.transform.position, camera.transform.forward)
                    : Vector3.Distance(p, camera.transform.position);
                var all = Enumerable.Range(0, quads.Count).ToArray();
                var orders = new[]
                {
                    all.OrderBy(q => s.copies[copyOf[q]].globalOrder).ThenByDescending(q => Dist(s.copies[copyOf[q]].anchor)).ThenBy(q => memberOf[q]).ToArray(),
                    all.OrderBy(q => s.copies[copyOf[q]].globalOrder).ThenByDescending(q => Dist(quads[q].center)).ToArray(),
                    all.OrderBy(q => s.copies[copyOf[q]].globalOrder).ThenBy(q => memberOf[q]).ThenByDescending(q => Dist(s.copies[copyOf[q]].anchor)).ToArray(),
                    all.OrderByDescending(q => Dist(s.copies[copyOf[q]].anchor)).ThenBy(q => memberOf[q]).ToArray(),
                };
                var row = new Row
                {
                    pipeline = pipeline, active = GraphicsSettings.currentRenderPipeline ? GraphicsSettings.currentRenderPipeline.GetType().Name : "built-in",
                    check = s.check, layout = s.layout, view = view.name,
                    mechanism = s.mech + (s.global == GlobalVia.RendererPriority ? "+RendererPriority" : ""),
                    required = s.required, control = s.control
                };
                var visible = live.renderers.Count > 0
                    ? " isVisible=[" + string.Join(",", live.renderers.Select(r => r.renderer.isVisible ? "1" : "0")) + "]"
                    : "";
                if (s.expectEmpty)
                {
                    var drawn = pixels.Count(p => Math.Max(p.r, Math.Max(p.g, p.b)) > 10);
                    row.pass = drawn == 0;
                    row.verdict = drawn == 0 ? "empty (culled)" : "drawn";
                    row.detail = "coloured pixels " + drawn + visible;
                    Report(row);
                    continue;
                }
                var masks = Coverage(camera, quads);
                var compared = 0;
                var mismatch = new int[orders.Length];
                var decisive = new List<int>[orders.Length];
                for (var o = 0; o < orders.Length; ++o) decisive[o] = new List<int>();
                for (var y = 0; y < Size; ++y)
                    for (var x = 0; x < Size; ++x)
                    {
                        var a = masks[y * (Size + 1) + x];
                        if (a < 0 || a != masks[y * (Size + 1) + x + 1] || a != masks[(y + 1) * (Size + 1) + x] ||
                            a != masks[(y + 1) * (Size + 1) + x + 1]) continue;
                        compared++;
                        var observed = pixels[y * Size + x];
                        var intended = Blend(a, orders[0], quads);
                        for (var o = 0; o < orders.Length; ++o)
                        {
                            var expected = o == 0 ? intended : Blend(a, orders[o], quads);
                            if (Differs(observed, expected, Tolerance)) mismatch[o]++;
                            if (o > 0 && MaxDiff(intended, expected) > 0.1f) decisive[o].Add(y * Size + x);
                        }
                    }
                var limit = Math.Max(3, (int)(compared * MismatchLimit));
                var matches = Enumerable.Range(0, orders.Length).Where(o => mismatch[o] <= limit).Select(o => OrderNames[o]).ToArray();
                row.pass = mismatch[0] <= limit && compared > 500;
                row.verdict = matches.Length > 0 ? string.Join("=", matches) : "none";
                var detail = new StringBuilder();
                detail.Append("compared " + compared + "; mismatches");
                for (var o = 0; o < orders.Length; ++o) detail.Append(" " + OrderNames[o] + "=" + mismatch[o]);
                detail.Append("; decisive vs");
                for (var o = 1; o < orders.Length; ++o) detail.Append(" " + OrderNames[o] + "=" + decisive[o].Count);
                for (var o = 1; o < orders.Length; ++o)
                {
                    if (decisive[o].Count == 0) continue;
                    var index = decisive[o][decisive[o].Count / 2];
                    var mask = masks[(index / Size) * (Size + 1) + index % Size];
                    detail.Append("; px(" + index % Size + "," + index / Size + ") obs=" + Rgb(pixels[index]) + " intended=" +
                        Rgb(Blend(mask, orders[0], quads)) + " " + OrderNames[o] + "=" + Rgb(Blend(mask, orders[o], quads)));
                }
                row.detail = detail + visible;
                Report(row);
            }
        }

        // Coverage bit mask per pixel corner ((Size+1)^2); -1 where a ray misses every plane test inconsistently.
        static int[] Coverage(Camera camera, List<QuadInfo> quads)
        {
            var masks = new int[(Size + 1) * (Size + 1)];
            for (var y = 0; y <= Size; ++y)
                for (var x = 0; x <= Size; ++x)
                {
                    var ray = camera.ScreenPointToRay(new Vector3(x, y, 0));
                    var mask = 0;
                    for (var q = 0; q < quads.Count; ++q)
                    {
                        var info = quads[q];
                        if (Mathf.Abs(ray.direction.z) < 1e-6f) continue;
                        var t = (info.center.z - ray.origin.z) / ray.direction.z;
                        if (t <= 0) continue;
                        var p = ray.origin + ray.direction * t - info.center;
                        if (Mathf.Abs(p.x) <= info.half && Mathf.Abs(p.y) <= info.half) mask |= 1 << q;
                    }
                    masks[y * (Size + 1) + x] = mask;
                }
            return masks;
        }

        static Vector3 Blend(int mask, int[] order, List<QuadInfo> quads)
        {
            var c = Vector3.zero;
            foreach (var q in order)
            {
                if ((mask >> q & 1) == 0) continue;
                var color = quads[q].color;
                c = new Vector3(color.x, color.y, color.z) * color.w + c * (1 - color.w);
            }
            return c;
        }

        static bool Differs(Color32 observed, Vector3 expected, float tolerance) =>
            Mathf.Abs(observed.r / 255f - expected.x) > tolerance || Mathf.Abs(observed.g / 255f - expected.y) > tolerance ||
            Mathf.Abs(observed.b / 255f - expected.z) > tolerance;

        static float MaxDiff(Vector3 a, Vector3 b) => Mathf.Max(Mathf.Abs(a.x - b.x), Mathf.Max(Mathf.Abs(a.y - b.y), Mathf.Abs(a.z - b.z)));
        static string Rgb(Color32 c) => "(" + c.r + "," + c.g + "," + c.b + ")";
        static string Rgb(Vector3 c) => "(" + Mathf.RoundToInt(c.x * 255) + "," + Mathf.RoundToInt(c.y * 255) + "," + Mathf.RoundToInt(c.z * 255) + ")";

        static Texture2D Read(RenderTexture target)
        {
            var previous = RenderTexture.active;
            RenderTexture.active = target;
            var image = new Texture2D(Size, Size, TextureFormat.RGBA32, false, true);
            image.ReadPixels(new Rect(0, 0, Size, Size), 0, 0);
            image.Apply();
            LiberaTestCapture.Save(image, "image");
            RenderTexture.active = previous;
            return image;
        }

        static void Save(Texture2D image, Scenario s, View view)
        {
            if (string.IsNullOrEmpty(Artifacts)) return;
            Directory.CreateDirectory(Artifacts);
            var name = string.Join("-", pipeline, s.check, s.layout, view.name, s.mech.ToString(),
                s.global == GlobalVia.RendererPriority ? "RendererPriority" : "") .TrimEnd('-') + ".png";
            File.WriteAllBytes(Path.Combine(Artifacts, name), image.EncodeToPNG());
        }

        static void Report(Row row)
        {
            rows.Add(row);
            Debug.Log("SORTSPIKE " + (row.pass ? "PASS" : "FAIL") + (row.required ? " [required]" : row.control ? " [control]" : "") +
                " " + row.pipeline + " (" + row.active + ") " + row.check + " " + row.layout + " " + row.view + " " + row.mechanism +
                " -> " + row.verdict + " | " + row.detail);
        }

        // ---- Driver ----

        static void Tick()
        {
            try
            {
                Require(EditorApplication.timeSinceStartup < deadline, "Timeout");
                if (Time.frameCount < after) return;
                if (live != null)
                {
                    Evaluate();
                    Teardown();
                }
                if (step >= steps.Count)
                {
                    Finish(null);
                    return;
                }
                var next = steps[step++];
                if (next is string name)
                {
                    pipeline = name;
                    var asset = name == "urp" ? urp : null;
                    GraphicsSettings.defaultRenderPipeline = asset;
                    QualitySettings.renderPipeline = null;
                    Debug.Log("SORTSPIKE pipeline " + name + (name == "urp" ? " (" + urpNote + ")" : "") +
                        " colorSpace=" + QualitySettings.activeColorSpace);
                    after = Time.frameCount + 5;
                    return;
                }
                Setup((Scenario)next);
                after = Time.frameCount + 3;
            }
            catch (Exception error) { Finish(error); }
        }

        static string Summary()
        {
            var text = new StringBuilder("SORTSPIKE summary (pass/total per pipeline, mechanism, check)\n");
            foreach (var g in rows.GroupBy(r => (r.pipeline, r.mechanism, r.check)))
                text.Append($"  {g.Key.pipeline,-8} {g.Key.mechanism,-34} {g.Key.check,-16} {g.Count(r => r.pass)}/{g.Count()}" +
                    (g.Any(r => r.required) ? " [required]" : g.Any(r => r.control) ? " [control]" : "") +
                    "  verdicts: " + string.Join(", ", g.Select(r => r.view + "=" + r.verdict)) + "\n");
            return text.ToString();
        }

        static void Finish(Exception error)
        {
            EditorApplication.update -= Tick;
            Camera.onPreCull -= OnPreCull;
            RenderPipelineManager.beginCameraRendering -= OnBeginCamera;
            SessionState.EraseBool(Key);
            try { Teardown(); } catch { }
            GraphicsSettings.defaultRenderPipeline = null;
            var failures = rows.Where(r => r.required && !r.pass).Select(r => r.pipeline + " " + r.check + " " + r.layout + " " + r.view + " " + r.mechanism).ToList();
            // The URP rows must really have rendered with URP active.
            if (rows.Any(r => r.pipeline == "urp" && r.active == "built-in") || rows.Any(r => r.pipeline == "builtin" && r.active != "built-in"))
                failures.Add("a row ran under the wrong render pipeline");
            // The controls must show that the test can tell the orders apart.
            foreach (var p in rows.Select(r => r.pipeline).Distinct())
            {
                if (rows.Any(r => r.pipeline == p && r.mechanism == "TrueBounds" && r.check == "1-local" && r.view == "front" && r.layout == "single" && r.pass))
                    failures.Add(p + " control TrueBounds matched the intended order (the test does not discriminate)");
                if (rows.Any(r => r.pipeline == p && r.mechanism == "QueuePerMember" && r.view == "front" && r.pass))
                    failures.Add(p + " control QueuePerMember matched the intended order (the test does not discriminate)");
            }
            var summary = Summary() + "Active pipelines: " + string.Join(", ", rows.Select(r => r.pipeline + "=" + r.active).Distinct()) + "\n" + (urp == null ? "URP: skipped (" + urpNote + ")\n" : "");
            if (!string.IsNullOrEmpty(Artifacts))
            {
                Directory.CreateDirectory(Artifacts);
                File.WriteAllText(Path.Combine(Artifacts, "summary.txt"), summary + string.Join("\n", rows.Select(r =>
                    (r.pass ? "PASS " : "FAIL ") + r.pipeline + " " + r.check + " " + r.layout + " " + r.view + " " + r.mechanism + " -> " + r.verdict + " | " + r.detail)));
            }
            Debug.Log(summary);
            if (error == null && failures.Count > 0) error = new InvalidOperationException("Required rows failed:\n  " + string.Join("\n  ", failures));
            if (error != null) Debug.LogError("Sort order spike FAILED: " + error);
            else Debug.Log("PASS: Unity draw order spike (#130): shared sort distance per camera keeps local order without interleaving");
            EditorApplication.Exit(error == null ? 0 : 1);
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
