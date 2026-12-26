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
        // A Render View no camera drew for this many frames is logged once.
        private const int UnseenFramesBeforeLog = 300;

        private static readonly List<LiberaFxRenderViews> tagged = new List<LiberaFxRenderViews>();
        private static readonly List<LiberaFxEffect> mappers = new List<LiberaFxEffect>();
        // Per frame: the view names each camera draws (tags + mappings); null = untagged (Game only).
        private static readonly Dictionary<Camera, List<string>> names = new Dictionary<Camera, List<string>>();
        // The same lists as Core reads them (UTF-8 names separated by ','), and the UTF-8 of each scope view asked for.
        private static readonly Dictionary<Camera, byte[]> lists = new Dictionary<Camera, byte[]>();
        private static readonly Dictionary<string, byte[]> viewBytes = new Dictionary<string, byte[]>(StringComparer.Ordinal);
        private static readonly Dictionary<string, (int first, int drawn, bool reported)> uses =
            new Dictionary<string, (int, int, bool)>(StringComparer.Ordinal);
        private static int builtFrame = -1;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void ResetStaticState()
        {
            tagged.Clear();
            mappers.Clear();
            names.Clear();
            lists.Clear();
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

        /// <summary>Whether camera draws a scope whose Render View is view.</summary>
        internal static bool Draws(Camera camera, string view)
        {
            view = Effective(view);
            Build();
            var list = camera && lists.TryGetValue(camera, out var found) ? found : null;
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
            foreach (var pair in lists)
                if (pair.Key && pair.Key.isActiveAndEnabled && NativeRenderViews.CameraDraws(bytes, pair.Value)) return pair.Key;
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
            var camera = effect.ResolveEffectCamera();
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
            names.Clear();
            lists.Clear();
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
            // A tag list with no valid name reads as untagged.
            var empty = new List<Camera>();
            foreach (var pair in names)
                if (pair.Value.Count == 0) empty.Add(pair.Key);
            foreach (var camera in empty) names.Remove(camera);
            foreach (var pair in names) lists[pair.Key] = NativeRenderViews.Utf8(string.Join(",", pair.Value));
        }

        private static List<string> Names(Camera camera)
        {
            if (!names.TryGetValue(camera, out var list)) names[camera] = list = new List<string>();
            return list;
        }

        internal static bool Valid(string name) => NativeRenderViews.ValidName(name);

        // Logs once a Render View that no camera drew for UnseenFramesBeforeLog frames.
        private static void Note(string view, bool drawn)
        {
            var frame = Time.frameCount;
            if (!uses.TryGetValue(view, out var use)) use = (frame, frame, false);
            if (drawn) use = (use.first, frame, false);
            else if (!use.reported && frame - Math.Max(use.first, use.drawn) > UnseenFramesBeforeLog)
            {
                use.reported = true;
                Debug.LogWarning($"LiberaFX: Render View '{view}' has no camera: no camera drew it for {UnseenFramesBeforeLog} frames. " +
                    "Add a Libera Render Views component listing it to a camera, or map one with SetCameraView.");
            }
            uses[view] = use;
        }
    }
}
