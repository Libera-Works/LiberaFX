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

        private readonly List<ulong> numbers = new List<ulong>();

        /// <summary>The Render View names this camera draws (letters, digits or '_', up to 32). Empty = Game. You get a copy: to change the
        /// list, set it.</summary>
        public string[] Views
        {
            get => (string[])views.Clone();
            set
            {
                views = value == null ? Array.Empty<string>() : (string[])value.Clone();
                OnValidate();
            }
        }

        /// <summary>The numbers of the valid names.</summary>
        internal List<ulong> Numbers => numbers;

        private void OnEnable()
        {
            OnValidate();
            LiberaFxRenderViewFilter.Register(this);
        }

        private void OnValidate()
        {
            numbers.Clear();
            foreach (var name in views)
                if (LiberaFxRenderViewFilter.Valid(name)) numbers.Add(LiberaFxSharedNameList.Number(name));
            LiberaFxRenderViewFilter.Changed();
        }

        private void OnDisable() => LiberaFxRenderViewFilter.Unregister(this);
    }

    /// <summary>
    /// Per-view drawing: the view lists of Unity's cameras (tags and effect mappings), by the numbers of
    /// their names (#388: no text is compared in a frame), the camera a scope evaluates its view-dependent
    /// parts for, and the log of a Render View no camera draws.
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    internal static class LiberaFxRenderViewFilter
    {
        internal static readonly LiberaFxName Game = LiberaFxSharedNameList.Name("Game");

        private static readonly List<LiberaFxRenderViews> tagged = new List<LiberaFxRenderViews>();
        private static readonly List<LiberaFxEffect> mappers = new List<LiberaFxEffect>();
        // The cameras with a list, in the order in which CameraFor asks them, and the numbers of the views that each draws. Made again after
        // a change only.
        private static readonly List<Camera> listed = new List<Camera>();
        private static readonly Dictionary<Camera, List<ulong>> known = new Dictionary<Camera, List<ulong>>();
        private static readonly Stack<List<ulong>> spare = new Stack<List<ulong>>();
        private static readonly Dictionary<ulong, (float drawn, bool reported)> uses = new Dictionary<ulong, (float drawn, bool reported)>();
        private static bool built;

        /// <summary>How often the lists were made.</summary>
        internal static int BuildsForTest { get; private set; }

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        private static void ResetStaticState()
        {
            tagged.Clear();
            mappers.Clear();
            listed.Clear();
            known.Clear();
            spare.Clear();
            uses.Clear();
            built = false;
        }

        internal static void Register(LiberaFxRenderViews views)
        {
            if (!tagged.Contains(views)) tagged.Add(views);
            built = false;
        }

        /// <summary>A tag's list changed: the next query makes the lists of the cameras again.</summary>
        internal static void Changed() => built = false;

        internal static void Unregister(LiberaFxRenderViews views)
        {
            tagged.Remove(views);
            built = false;
        }

        /// <summary>An effect that maps cameras to views (SetCameraView), or whose mapping changed; active false: it has none, or it is off.</summary>
        internal static void RegisterMapper(LiberaFxEffect effect, bool active)
        {
            if (active) { if (!mappers.Contains(effect)) mappers.Add(effect); }
            else if (!mappers.Remove(effect)) return;
            built = false;
        }

        /// <summary>The scope's Render View: "no name" reads Game.</summary>
        internal static LiberaFxName Effective(LiberaFxName view) => view.Id == 0 && view.Text.Length == 0 ? Game : view;

        /// <summary>#579: while an effect is played for the driver, its camera: it draws every view.</summary>
        internal static Camera Rehearsal;

        /// <summary>Whether camera draws a scope whose Render View is view.</summary>
        internal static bool Draws(Camera camera, LiberaFxName view)
        {
            if (Rehearsal) return camera == Rehearsal;
            view = Effective(view);
            Build();
            // A name that Core refused has the number 0: no camera draws it.
            var draws = camera && known.TryGetValue(camera, out var list) ? view.Id != 0 && list.Contains(view.Id) : view == Game;
            Note(view, draws);
            return draws;
        }

        /// <summary>
        /// The camera a scope that draws into view evaluates for (Render Graph view, ribbon facing, Camera bounds):
        /// for Game, fallback (the effect's camera); for another view, the first camera that draws it, else fallback.
        /// </summary>
        internal static Camera CameraFor(LiberaFxName view, Camera fallback)
        {
            view = Effective(view);
            if (view == Game || view.Id == 0) return fallback;
            Build();
            foreach (var camera in listed)
                if (camera && camera.isActiveAndEnabled && known[camera].Contains(view.Id)) return camera;
            return fallback;
        }

        /// <summary>
        /// #566: the camera of a part that is built once for every camera (a decal, a CPU renderer's Render Texture slot): the camera
        /// given, else for Game the effect's (LiberaFxEffect.ResolveEffectCamera), for another view the first that draws it. A
        /// part that does not read the camera (viewDependent, LIBERA_VIEW_DEPENDENT_* bits) does not search for the effect.
        /// once: no camera gets a build of its own (a decal, a slot). While no camera is enabled it keeps the effect's last one, which the
        /// game may render by hand (Camera.Render).
        /// </summary>
        internal static Camera EffectCamera(LiberaFxName view, Transform owner, uint viewDependent, Camera given = null, bool once = false)
        {
            if (given) return CameraFor(view, given);
            if (viewDependent == 0) return CameraFor(view, Camera.main);
            var effect = owner ? owner.GetComponentInParent<LiberaFxEffect>(true) : null;
            if (!effect) return CameraFor(view, Camera.main);
            var camera = effect.FindEffectCamera();
            return CameraFor(view, camera || !once ? camera : effect.LastEffectCamera);
        }

        private static void Build()
        {
            if (built) return;
            built = true;
            ++BuildsForTest;
            listed.Clear();
            foreach (var list in known.Values)
            {
                list.Clear();
                spare.Push(list);
            }
            known.Clear();
            for (var index = tagged.Count - 1; index >= 0; --index)
            {
                var item = tagged[index];
                if (!item) { tagged.RemoveAt(index); continue; }
                if (item.TryGetComponent<Camera>(out var camera))
                    foreach (var number in item.Numbers) Add(camera, number);
            }
            for (var index = mappers.Count - 1; index >= 0; --index)
            {
                var effect = mappers[index];
                if (!effect) { mappers.RemoveAt(index); continue; }
                foreach (var mapped in effect.MappedViews)
                    if (mapped.Value.draws && mapped.Value.camera) Add(mapped.Value.camera, mapped.Key);
            }
        }

        // A camera without a valid name has no list: it draws Game.
        private static void Add(Camera camera, ulong number)
        {
            if (!known.TryGetValue(camera, out var list))
            {
                known.Add(camera, list = spare.Count > 0 ? spare.Pop() : new List<ulong>());
                listed.Add(camera);
            }
            if (!list.Contains(number)) list.Add(number);
        }

        internal static bool Valid(string name) => NativeRenderViews.ValidName(name);

        // Logs once a Render View that no camera drew for LIBERA_RENDER_VIEW_UNSEEN_MS.
        private static void Note(LiberaFxName view, bool drawn)
        {
            var now = Time.realtimeSinceStartup;
            if (!uses.TryGetValue(view.Id, out var use)) use = (now, false);
            if (drawn) use = (now, false);
            else if (!use.reported && now - use.drawn > LiberaNative.LIBERA_RENDER_VIEW_UNSEEN_MS / 1000f)
            {
                use.reported = true;
                Debug.LogWarning($"LiberaFX: Render View '{view}' has no camera: no camera drew it for {LiberaNative.LIBERA_RENDER_VIEW_UNSEEN_MS / 1000} seconds. " +
                    "Add a Libera Render Views component listing it to a camera, or map one with SetCameraView.");
            }
            uses[view.Id] = use;
        }
    }
}
