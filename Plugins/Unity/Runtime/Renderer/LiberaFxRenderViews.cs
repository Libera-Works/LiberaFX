using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// #128 per-view drawing (docs/design/camera-views.md "Drawing per view"): the Render Views a camera draws. A camera
    /// without this component draws only Game; a camera with it draws exactly the listed views ("Game" may be one of
    /// them). A camera an effect maps to a view (SetCameraView) also draws that view. Every package
    /// scope names its Render View ("renderView", Game by default); its renderers draw only into cameras that draw it.
    /// </summary>
    [AddComponentMenu("LIBERA FX/Libera Render Views")]
    // Edit mode too: editor previews and batch captures draw per view, and OnEnable registers the tag only when it runs.
    [ExecuteAlways]
    [DisallowMultipleComponent]
    [RequireComponent(typeof(Camera))]
    public sealed class LiberaFxRenderViews : MonoBehaviour
    {
        [SerializeField] private string[] views = Array.Empty<string>();

        /// <summary>The Render View names this camera draws (letters, digits or '_', up to 32). Empty = Game.</summary>
        public string[] Views
        {
            get => views;
            set
            {
                views = value ?? Array.Empty<string>();
                LiberaFxRenderViewFilter.Changed();
            }
        }

        private void OnEnable() => LiberaFxRenderViewFilter.Register(this);
        private void OnValidate() => LiberaFxRenderViewFilter.Changed();
        private void OnDisable() => LiberaFxRenderViewFilter.Unregister(this);
    }

    /// <summary>
    /// Per-view drawing: the view lists of Unity's cameras (tags and effect mappings), which Core's Render View rules
    /// (Renderer.h) match against a scope's Render View, the camera a scope evaluates its view-dependent
    /// parts for, and the log of a Render View no camera draws.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal static class LiberaFxRenderViewFilter
    {
        internal const string Game = "Game";

        private static readonly List<LiberaFxRenderViews> tagged = new List<LiberaFxRenderViews>();
        private static readonly List<LiberaFxEffect> mappers = new List<LiberaFxEffect>();
        // The view names one camera draws (tags + mappings), read again each frame and kept, so that a frame without a change allocates nothing (#388).
        private sealed class CameraViews
        {
            internal Camera camera;
            internal bool isListed;
            internal readonly List<string> names = new List<string>();
            private readonly List<string> written = new List<string>();
            internal byte[] bytes; // as Core reads them (UTF-8, separated by ','); null: no valid name, so untagged (Game only)

            internal void Write()
            {
                var same = names.Count == written.Count;
                for (var index = 0; same && index < names.Count; ++index) same = names[index] == written[index];
                if (same) return;
                written.Clear();
                written.AddRange(names);
                bytes = names.Count == 0 ? null : NativeRenderViews.Utf8(string.Join(",", names));
            }
        }

        // This frame's cameras with a list, in the order in which CameraFor asks them, and the same by camera.
        private static readonly List<CameraViews> listed = new List<CameraViews>();
        private static readonly Dictionary<Camera, CameraViews> known = new Dictionary<Camera, CameraViews>();
        // The UTF-8 of each scope view asked for.
        private static readonly Dictionary<string, byte[]> viewBytes = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        private static readonly Dictionary<string, (float drawn, bool reported)> uses =
            new Dictionary<string, (float drawn, bool reported)>(StringComparer.Ordinal);
        private static int builtFrame = -1;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void ResetStaticState()
        {
            tagged.Clear();
            mappers.Clear();
            listed.Clear();
            known.Clear();
            viewBytes.Clear();
            uses.Clear();
            builtFrame = -1;
        }

        internal static void Register(LiberaFxRenderViews views)
        {
            if (!tagged.Contains(views)) tagged.Add(views);
            builtFrame = -1;
        }

        /// <summary>A tag's list changed: rebuild the camera names on the next query.</summary>
        internal static void Changed() => builtFrame = -1;

        internal static void Unregister(LiberaFxRenderViews views)
        {
            tagged.Remove(views);
            builtFrame = -1;
        }

        /// <summary>An effect whose camera mapping (SetCameraView) may tag cameras.</summary>
        internal static void RegisterMapper(LiberaFxEffect effect, bool active)
        {
            if (active) { if (!mappers.Contains(effect)) mappers.Add(effect); }
            else mappers.Remove(effect);
            builtFrame = -1;
        }

        /// <summary>The scope's Render View: empty reads Game.</summary>
        internal static string Effective(string view) => string.IsNullOrEmpty(view) ? Game : view;

        /// <summary>#579: while an effect is played for the driver, its camera: it draws every view.</summary>
        internal static Camera Rehearsal;

        /// <summary>Whether camera draws a scope whose Render View is view.</summary>
        internal static bool Draws(Camera camera, string view)
        {
            if (Rehearsal) return camera == Rehearsal;
            view = Effective(view);
            Build();
            var list = camera && known.TryGetValue(camera, out var found) ? found.bytes : null;
            var draws = NativeRenderViews.CameraDraws(ViewBytes(view), list);
            Note(view, draws);
            return draws;
        }

        /// <summary>
        /// The camera a scope that draws into view evaluates for (Render Graph view, ribbon facing, Camera bounds):
        /// for Game, fallback (the effect's camera); for another view, the first camera that draws it, else fallback.
        /// </summary>
        internal static Camera CameraFor(string view, Camera fallback)
        {
            view = Effective(view);
            if (view == Game) return fallback;
            Build();
            var bytes = ViewBytes(view);
            foreach (var views in listed)
                if (views.bytes != null && views.camera && views.camera.isActiveAndEnabled && NativeRenderViews.CameraDraws(bytes, views.bytes)) return views.camera;
            return fallback;
        }

        /// <summary>
        /// #566: the camera of a part that is built once for every camera (a decal, a CPU renderer's Render Texture slot): the camera
        /// given, else for Game the effect's (LiberaFxEffect.ResolveEffectCamera), for another view the first that draws it. A
        /// part that does not read the camera (viewDependent, LIBERA_VIEW_DEPENDENT_* bits) does not search for the effect.
        /// once: no camera gets a build of its own (a decal, a slot). While no camera is enabled it keeps the effect's last one, which the
        /// game may render by hand (Camera.Render).
        /// </summary>
        internal static Camera EffectCamera(string view, Transform owner, uint viewDependent, Camera given = null, bool once = false)
        {
            if (given) return CameraFor(view, given);
            if (viewDependent == 0) return CameraFor(view, Camera.main);
            var effect = owner ? owner.GetComponentInParent<LiberaFxEffect>(true) : null;
            if (!effect) return CameraFor(view, Camera.main);
            var camera = effect.FindEffectCamera();
            return CameraFor(view, camera || !once ? camera : effect.LastEffectCamera);
        }

        private static byte[] ViewBytes(string view)
        {
            if (!viewBytes.TryGetValue(view, out var bytes)) viewBytes[view] = bytes = NativeRenderViews.Utf8(view);
            return bytes;
        }

        private static void Build()
        {
            if (builtFrame == Time.frameCount) return;
            builtFrame = Time.frameCount;
            foreach (var views in listed)
            {
                views.names.Clear();
                views.isListed = false;
            }
            listed.Clear();
            for (var index = tagged.Count - 1; index >= 0; --index)
            {
                var item = tagged[index];
                if (!item) { tagged.RemoveAt(index); continue; }
                var camera = item.GetComponent<Camera>();
                if (!camera) continue;
                var list = Names(camera);
                foreach (var name in item.Views)
                    if (Valid(name) && !list.Contains(name)) list.Add(name);
            }
            for (var index = mappers.Count - 1; index >= 0; --index)
            {
                var effect = mappers[index];
                if (!effect) { mappers.RemoveAt(index); continue; }
                effect.ForEachMappedView((name, camera) =>
                {
                    if (!camera || !Valid(name)) return;
                    var list = Names(camera);
                    if (!list.Contains(name)) list.Add(name);
                });
            }
            foreach (var views in listed) views.Write();
            if (known.Count == listed.Count) return;
            known.Clear(); // of cameras that are gone or have no list any more
            foreach (var views in listed) known.Add(views.camera, views);
        }

        private static List<string> Names(Camera camera)
        {
            if (!known.TryGetValue(camera, out var views)) known[camera] = views = new CameraViews { camera = camera };
            if (!views.isListed) listed.Add(views);
            views.isListed = true;
            return views.names;
        }

        internal static bool Valid(string name) => NativeRenderViews.ValidName(name);

        // Logs once a Render View that no camera drew for LIBERA_RENDER_VIEW_UNSEEN_MS.
        private static void Note(string view, bool drawn)
        {
            var now = Time.realtimeSinceStartup;
            if (!uses.TryGetValue(view, out var use)) use = (now, false);
            if (drawn) use = (now, false);
            else if (!use.reported && now - use.drawn > LiberaNative.LIBERA_RENDER_VIEW_UNSEEN_MS / 1000f)
            {
                use.reported = true;
                Debug.LogWarning($"LiberaFX: Render View '{view}' has no camera: no camera drew it for {LiberaNative.LIBERA_RENDER_VIEW_UNSEEN_MS / 1000} seconds. " +
                    "Add a Libera Render Views component listing it to a camera, or map one with SetCameraView.");
            }
            uses[view] = use;
        }
    }
}
