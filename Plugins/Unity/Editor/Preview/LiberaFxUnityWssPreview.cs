#if UNITY_EDITOR
using System;
using System.Buffers.Binary;
using System.Diagnostics;
using System.Linq;
using System.Text;
using UnityEditor;
using LiberaFx.Unity.Editor;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>The effect that a live preview shows, in the Scene view. LiberaFxLivePreview says what to do.</summary>
    internal sealed class LiberaFxUnityWssPreview : IDisposable, ILiberaFxPreviewEffect
    {
        // #239 the preview plays in the Scene view: its GameObjects live in the edited scene under one root, hidden and
        // never saved (HideAndDontSave), and every Scene view camera draws them like any other object of the scene.
        private GameObject root;
        // Place at (#239, as Godot's): the world origin or a GameObject the root follows while it moves.
        private Transform follow;
        private LiberaFxEffectAsset package;
        private LiberaFxUnityBindingAsset bindings;
        private LiberaFxEffect effect;
        // #179 the editor's preview motion: one owner matrix per instance (row-major, column vectors, effect space =
        // Unity space). Instance 0 is `effect`; Random scatter adds copies of the same package, each its own instance.
        private readonly System.Collections.Generic.List<LiberaFxEffect> copies =
            new System.Collections.Generic.List<LiberaFxEffect>();
        private Matrix4x4[] instanceMatrices = { Matrix4x4.identity };
        private NativePreviewClock clock; // of the package on show
        // #179 the instances step together in one effect world, so they write and read World Fields together.
        private readonly LiberaFxPreviewWorld world = new LiberaFxPreviewWorld();
        private readonly System.Collections.Generic.List<LiberaFxEffect> stepping =
            new System.Collections.Generic.List<LiberaFxEffect>();
        // #109/#145: the editor's tier preview, -1 = the project's mapping. Only this preview's effect uses it, and the
        // editor sends it before a program, so the first spawns already run at it.
        private int qualityTier = -1;
        private LiberaFxPreviewStatistics stopped; // what the effect told when an error ended it; it is gone since then
        private bool stoppedNow;

        internal GameObject PreviewObject => effect ? effect.gameObject : null;
        internal int InstanceCount => effect ? 1 + copies.Count : 0;
        internal LiberaFxEffect Instance(int index) => index == 0 ? effect : copies[index - 1];
        /// <summary>#263: what the editor hears about the effect and its copies.</summary>
        public LiberaFxPreviewStatistics Statistics => stopped ?? LiberaFxPreviewStatistics.Read(Instances(), failedStart, drawBoxes);
        public string Error { get; private set; }
        private LiberaGpuDrawBoxes drawBoxes; // #413: of this program, over all its replays
        private string failedStart; // #445: the report of an effect that stopped in its first step
        internal bool IsSeeking => effect && effect.State != LiberaFxEffectState.Finished && clock.IsBehind(effect.SteppedSeconds);
        internal int QualityTier => qualityTier;

        internal Transform Root => root ? root.transform : null;
        internal Transform Follow => follow;

        /// <summary>
        /// The camera the effect sees as its Game view (the LIBERA FX camera input): the Scene view the user worked in
        /// last. Several Scene views all draw the effect, each with its own LOD band; only this one feeds the camera
        /// input. Tests supply their own camera.
        /// </summary>
        internal Func<Camera> SceneCamera { get; set; } = DefaultSceneCamera;

        internal static Camera DefaultSceneCamera()
        {
            var last = SceneView.lastActiveSceneView;
            if (last && last.camera) return last.camera;
            foreach (var view in SceneView.sceneViews)
                if (view is SceneView sceneView && sceneView.camera) return sceneView.camera;
            return null;
        }

        /// <summary>Place at: null = the world origin, else the effect follows this GameObject (#239).</summary>
        internal void PlaceAt(Transform target)
        {
            follow = target;
            FollowPlacement();
        }

        /// <summary>
        /// Every editor update while connected: follow the placement, take the Scene view camera, step toward the
        /// preview time and repaint the Scene views, so the effect plays without entering Play mode.
        /// </summary>
        public void Tick()
        {
            if (!effect) return;
            FollowPlacement();
            var camera = SceneCamera?.Invoke();
            foreach (var instance in Instances()) instance.EffectCameraOverride = camera;
            Try(StepTowardTarget);
            SceneView.RepaintAll();
        }

        public bool TakeStopped()
        {
            var now = stoppedNow;
            stoppedNow = false;
            return now;
        }

        // An error ends the effect, not the connection: the next package plays again.
        private bool Try(Action action, string message = "Unity preview stopped: ")
        {
            try
            {
                action();
                return true;
            }
            catch (Exception error)
            {
                stopped = LiberaFxPreviewStatistics.Read(Instances(), failedStart, drawBoxes);
                stoppedNow = true;
                Clear();
                Error = message + error.Message;
                return false;
            }
        }

        private void FollowPlacement()
        {
            if (!root) return;
            var target = follow ? follow : null;
            root.transform.SetPositionAndRotation(target ? target.position : Vector3.zero, target ? target.rotation : Quaternion.identity);
            root.transform.localScale = target ? target.lossyScale : Vector3.one;
            foreach (var instance in Instances()) instance.SynchronizeOwnerTransform();
        }

        // ---- What the live preview library asks for ----

        /// <summary>A Unity package's payload: "LFXU", the byte count of the binding metadata (int32), the metadata (UTF-8 JSON) and
        /// the package. This is the byte count.</summary>
        private static int BindingsOf(byte[] payload)
        {
            if (payload.Length <= 8 || payload[0] != 'L' || payload[1] != 'F' || payload[2] != 'X' || payload[3] != 'U')
                throw new InvalidOperationException("This is not a package for Unity.");
            var size = BinaryPrimitives.ReadInt32LittleEndian(payload.AsSpan(4));
            return size > 0 && size <= 1024 * 1024 && size < payload.Length - 8 ? size
                : throw new InvalidOperationException("Invalid Unity preview binding metadata.");
        }

        private static LiberaFxEffectAsset PackageOf(byte[] payload, int bindings)
        {
            var package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            package.hideFlags = HideFlags.HideAndDontSave;
            package.SetPackageBytes(payload.AsSpan(8 + bindings).ToArray());
            return package;
        }

        /// <summary>The package and the bindings of a payload; whoever asks destroys both.</summary>
        internal static (LiberaFxEffectAsset package, LiberaFxUnityBindingAsset bindings) Read(byte[] payload)
        {
            var size = BindingsOf(payload);
            var bindings = LiberaFxUnityResourceIdentityAdapter.CreatePreviewBindings(Encoding.UTF8.GetString(payload, 8, size));
            return (PackageOf(payload, size), bindings);
        }

        /// <summary>False: nothing plays, and Error says why.</summary>
        public bool AcceptPackage(byte[] payload, bool playing, double timeSeconds)
        {
            Error = failedStart = null;
            stopped = null;
            var plays = Try(() =>
            {
                var size = BindingsOf(payload);
                Clear();
                bindings = LiberaFxUnityResourceIdentityAdapter.CreatePreviewBindings(Encoding.UTF8.GetString(payload, 8, size));
                package = PackageOf(payload, size);
                drawBoxes = new LiberaGpuDrawBoxes();
                Restart();
                clock = new NativePreviewClock();
                clock.SetTime(timeSeconds);
                StepTowardTarget();
            }, "Unity preview could not apply the package: ");
            stoppedNow = false; // the library sends the report of a refused package by itself
            return plays;
        }

        /// <summary>The editor's time; Tick, which follows the messages of a frame, steps to it.</summary>
        public void SetPlayback(bool playing, double timeSeconds)
        {
            if (effect) Try(() => clock.SetTime(timeSeconds));
        }

        public NativeResult ApplyParameters(byte[] json)
        {
            if (!effect) return NativeResult.NotReady;
            var result = NativeResult.Ok;
            foreach (var instance in Instances())
            {
                result = instance.ApplyParameterDelta(json);
                if (result == NativeResult.Ok) result = instance.RefreshPreview();
                if (result != NativeResult.Ok) break;
            }
            return result;
        }

        /// <summary>#179 one matrix for each instance; with another number of them all start again together.</summary>
        public void SetInstances(Matrix4x4[] matrices)
        {
            var recreate = matrices.Length != instanceMatrices.Length;
            instanceMatrices = matrices;
            if (!recreate || !effect) PlaceInstances();
            else Try(Restart);
        }

        // #146/#185 the editor's LOD preview.
        public void SetLodDistance(double metres) => LiberaFxLodViews.DistanceOverride = metres;

        public void SetQuality(int tier)
        {
            qualityTier = tier;
            foreach (var instance in Instances()) instance.PreviewQualityTier = tier;
        }

        public void SendSignal(string nodeId)
        {
            foreach (var instance in Instances()) instance.DispatchSignal(nodeId);
        }

        public void Reset()
        {
            Clear();
            instanceMatrices = new[] { Matrix4x4.identity };
            Error = failedStart = null;
            stopped = null;
        }

        public void End()
        {
            Reset();
            qualityTier = -1;
            LiberaFxLodViews.DistanceOverride = -1;
        }

        // Every instance takes the same steps, each step one frame of the preview's world.
        internal void StepTowardTarget()
        {
            if (!effect) return;
            var stopwatch = Stopwatch.StartNew();
            for (var steps = 0;;)
            {
                var order = clock.Next(SteppedSeconds, steps, stopwatch.Elapsed.TotalMilliseconds, out var delta);
                if (order == LiberaNative.LIBERA_PREVIEW_CLOCK_RESTART)
                {
                    Restart();
                    continue;
                }
                if (order == LiberaNative.LIBERA_PREVIEW_CLOCK_DONE) break;
                stepping.Clear();
                stepping.AddRange(Instances());
                if (!world.Step(stepping, SteppedSeconds + delta, delta, out var result)) break; // all have finished
                if (result != NativeResult.Ok)
                {
                    var failed = stepping.Find(instance => instance && !string.IsNullOrEmpty(instance.LastError));
                    throw new InvalidOperationException("Could not advance Unity preview: " + (failed ? failed.LastError : result.ToString()));
                }
                ++steps;
            }
        }

        // The instances start together; one that has finished stands still.
        private double SteppedSeconds => Instances().Max(instance => instance.SteppedSeconds);

        private void Restart()
        {
            DestroyEffect();
            // A fresh world: what the last run left in it (lingering wind) does not blow into the replay.
            world.Dispose();
            failedStart = null;
            effect = CreateInstance(0);
            for (var index = 1; index < instanceMatrices.Length; index++) copies.Add(CreateInstance(index));
        }

        private LiberaFxEffect CreateInstance(int index)
        {
            if (!root)
            {
                root = new GameObject("LIBERA FX preview") { hideFlags = HideFlags.HideAndDontSave };
                root.AddComponent<LiberaFxPostProcessController>(); // without one an effect does not change the screen
                FollowPlacement();
            }
            var owner = new GameObject(index == 0 ? "LIBERA FX WSS preview" : "LIBERA FX WSS preview " + index) { hideFlags = HideFlags.HideAndDontSave };
            owner.transform.SetParent(root.transform, false);
            owner.SetActive(false);
            Place(owner.transform, instanceMatrices[index]);
            var instance = owner.AddComponent<LiberaFxEffect>();
            instance.EffectCameraOverride = SceneCamera?.Invoke();
            instance.PreviewQualityTier = qualityTier;
            instance.KeepsPreviewReport = true;
            instance.DrawBoxes = drawBoxes;
            if (instance.ConfigureForSession(package, bindings, true) != NativeResult.Ok)
            {
                throw new InvalidOperationException("Could not configure Unity preview.");
            }
            owner.SetActive(true);
            if (instance.Play() != NativeResult.Ok || instance.WaitsForLibraries)
            {
                failedStart = instance.PreviewReport;
                throw new InvalidOperationException("Could not play Unity preview: " + instance.LastError);
            }
            return instance;
        }

        private System.Collections.Generic.IEnumerable<LiberaFxEffect> Instances()
        {
            if (effect) yield return effect;
            foreach (var copy in copies)
                if (copy) yield return copy;
        }

        private void PlaceInstances()
        {
            var index = 0;
            foreach (var instance in Instances())
            {
                Place(instance.transform, instanceMatrices[Math.Min(index++, instanceMatrices.Length - 1)]);
                instance.SynchronizeOwnerTransform();
            }
        }

        private static void Place(Transform owner, Matrix4x4 matrix)
        {
            owner.localPosition = matrix.GetColumn(3);
            owner.localRotation = matrix.rotation;
        }

        private void DestroyEffect()
        {
            foreach (var instance in Instances())
            {
                LiberaFxEditModeEffects.Destroy(instance.gameObject);
            }
            copies.Clear();
            effect = null;
            if (root) UnityEngine.Object.DestroyImmediate(root);
            root = null;
        }

        internal void Clear()
        {
            DestroyEffect();
            drawBoxes?.Dispose();
            drawBoxes = null;
            if (package)
            {
                UnityEngine.Object.DestroyImmediate(package);
            }
            if (bindings)
            {
                UnityEngine.Object.DestroyImmediate(bindings);
            }
            package = null;
            bindings = null;
            clock?.Dispose();
            clock = null;
        }

        public void Dispose()
        {
            End();
            world.Dispose();
            follow = null;
        }
    }
}
#endif
