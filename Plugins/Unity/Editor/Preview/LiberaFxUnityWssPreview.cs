#if UNITY_EDITOR
using System;
using System.Buffers.Binary;
using System.Diagnostics;
using System.Text;
using UnityEditor;
using UnityEngine;

namespace LiberaFx.Unity
{
    internal sealed class LiberaFxUnityWssPreview : IDisposable, ILiberaFxPreviewTarget
    {
        private const int MaxCatchupStepsPerFrame = 60;
        private const double MaxCatchupMilliseconds = 8.0;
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
        private readonly LiberaFxPreviewClient client = new LiberaFxPreviewClient();
        // #179 the instances step together in one effect world, so they write and read World Fields together.
        private readonly LiberaFxPreviewWorld world = new LiberaFxPreviewWorld();
        private readonly System.Collections.Generic.List<LiberaFxEffect> stepping =
            new System.Collections.Generic.List<LiberaFxEffect>();
        private double targetTime;
        // #109/#145: the editor's tier preview, -1 = the project's mapping. Only this preview's effect uses it, and the
        // editor sends it before a program, so the first spawns already run at it.
        private int qualityTier = -1;
        // A frame the sequence cursor could not place: ask the editor once for a fresh program (as Unreal and Godot do).
        private bool resyncWanted;
        private bool resyncSent;

        internal GameObject PreviewObject => effect ? effect.gameObject : null;
        internal int InstanceCount => effect ? 1 + copies.Count : 0;
        internal LiberaFxEffect Instance(int index) => index == 0 ? effect : copies[index - 1];
        /// <summary>#263: the "statistics" message for the effect and its copies, or null when nothing plays.</summary>
        internal string StatisticsMessage(ulong programSequence) => LiberaFxPreviewStatistics.Build(Instances(), programSequence, failedStart, drawBoxes);
        private LiberaGpuDrawBoxes drawBoxes; // #413: of this program, over all its replays
        private string failedStart; // #445: the report of an effect that stopped in its first step
        internal bool IsSeeking => effect && effect.State != LiberaFxEffectState.Finished && effect.SteppedSeconds + 1e-6 < targetTime;
        internal double TargetTime => targetTime;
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
        internal void Tick()
        {
            if (!effect) return;
            FollowPlacement();
            var camera = SceneCamera?.Invoke();
            foreach (var instance in Instances()) instance.EffectCameraOverride = camera;
            StepTowardTarget();
            SceneView.RepaintAll();
        }

        private void FollowPlacement()
        {
            if (!root) return;
            var target = follow ? follow : null;
            root.transform.SetPositionAndRotation(target ? target.position : Vector3.zero, target ? target.rotation : Quaternion.identity);
            root.transform.localScale = target ? target.lossyScale : Vector3.one;
            foreach (var instance in Instances()) instance.SynchronizeOwnerTransform();
        }

        /// <summary>
        /// One preview message. Core decodes it, its sequence cursor drops stale frames, and libera_preview_dispatch
        /// hands program, playback and scene frames to this preview (ILiberaFxPreviewTarget); control frames are Unity's.
        /// </summary>
        internal bool Apply(byte[] frame, out ulong acknowledgement, out string diagnostic)
        {
            acknowledgement = 0;
            diagnostic = null;
            switch (client.Handle(frame, this, out var message))
            {
                case LiberaFxPreviewOutcome.Control:
                    return ApplyControl(message.text);
                case LiberaFxPreviewOutcome.CompileError:
                    Clear();
                    diagnostic = message.text;
                    return false;
                case LiberaFxPreviewOutcome.Applied:
                    break;
                case LiberaFxPreviewOutcome.Resync:
                    // Playback that does not build on the frame Unity holds (scene commands are not frames of the sequence).
                    if (!resyncSent && message.kind == NativePreview.FramePlayback) resyncWanted = true;
                    return false;
                default:
                    return false;
            }
            if (message.kind == NativePreview.FrameProgram) resyncSent = false;
            if (message.kind == NativePreview.FrameScene) return true;
            var target = message.timeSeconds;
            if (target < 0)
            {
                throw new InvalidOperationException("Unity preview requires a finite non-negative playback time.");
            }
            // The preview clock: the editor went back in time, so the host restarts before stepping toward it.
            if (client.NeedsRestart(target, effect ? effect.SteppedSeconds : 0, message.playing) &&
                message.kind != NativePreview.FrameProgram)
            {
                Restart();
            }
            targetTime = target;
            StepTowardTarget();
            acknowledgement = message.kind == NativePreview.FrameProgram ? message.sequence : 0;
            return true;
        }

        /// <summary>True once per lost frame sequence: the caller sends {"type":"resync"} to the editor.</summary>
        internal bool TakeResyncRequest()
        {
            if (!resyncWanted) return false;
            resyncWanted = false;
            resyncSent = true;
            return true;
        }

        private bool ApplyControl(string json)
        {
            var control = JsonUtility.FromJson<PreviewControl>(json);
            if (control?.type == "preview_motion")
            {
                var lanes = control.matrices;
                if (lanes == null || lanes.Length == 0 || lanes.Length % 16 != 0 || lanes.Length > 16 * 64 ||
                    Array.Exists(lanes, lane => double.IsNaN(lane) || double.IsInfinity(lane) || Math.Abs(lane) > 1000))
                    return false;
                var matrices = new Matrix4x4[lanes.Length / 16];
                for (var index = 0; index < matrices.Length; index++)
                {
                    var matrix = new Matrix4x4();
                    for (var row = 0; row < 4; row++)
                        for (var column = 0; column < 4; column++)
                            matrix[row, column] = (float)lanes[index * 16 + row * 4 + column];
                    if (matrix.GetRow(3) != new Vector4(0, 0, 0, 1)) return false;
                    matrices[index] = matrix;
                }
                var recreate = matrices.Length != instanceMatrices.Length;
                instanceMatrices = matrices;
                if (recreate && effect && package)
                {
                    // Every instance starts the package again and catches up to the preview time together.
                    Restart();
                    StepTowardTarget();
                }
                else PlaceInstances();
                return true;
            }
            if (control?.type == "preview_quality")
            {
                // #109 editor tier preview: -1 returns to the project's quality mapping.
                if (control.tier < -1 || control.tier > 4) return false;
                qualityTier = control.tier;
                foreach (var instance in Instances()) instance.PreviewQualityTier = qualityTier;
                return true;
            }
            if (control?.type == "preview_lod_distance")
            {
                // #146/#185 editor LOD preview: a fixed distance in metres for every camera, -1 = Auto.
                if (double.IsNaN(control.distance) || double.IsInfinity(control.distance) || (control.distance < 0 && control.distance != -1))
                    return false;
                LiberaFxLodViews.DistanceOverride = control.distance;
                return true;
            }
            if (control?.type == "unity_preview_signals")
            {
                if (effect && control.requests != null)
                {
                    foreach (var req in control.requests)
                    {
                        if (req != null && !string.IsNullOrEmpty(req.nodeId))
                            foreach (var instance in Instances()) instance.DispatchSignal(req.nodeId);
                    }
                }
                return true;
            }
            if (control?.type != "preview_reset") return false;
            Clear();
            instanceMatrices = new[] { Matrix4x4.identity };
            client.Reset();
            return true;
        }

        // A Unity program frame's payload: "LFXU", the binding metadata's byte count (int32), the metadata (UTF-8 JSON)
        // and the package bytes.
        NativeResult ILiberaFxPreviewTarget.LoadPackage(byte[] payload, bool playing, double playbackRate)
        {
            if (payload.Length <= 8 || payload[0] != 'L' || payload[1] != 'F' || payload[2] != 'X' || payload[3] != 'U')
                return NativeResult.InvalidBinary;
            var size = BinaryPrimitives.ReadInt32LittleEndian(payload.AsSpan(4));
            if (size <= 0 || size > 1024 * 1024 || size >= payload.Length - 8)
            {
                throw new InvalidOperationException("Invalid Unity preview binding metadata.");
            }
            Clear();
            bindings = LiberaFxUnityResourceIdentityAdapter.CreatePreviewBindings(Encoding.UTF8.GetString(payload, 8, size));
            package = ScriptableObject.CreateInstance<LiberaFxEffectAsset>();
            package.hideFlags = HideFlags.HideAndDontSave;
            package.SetPackageBytes(payload.AsSpan(8 + size).ToArray());
            drawBoxes = new LiberaGpuDrawBoxes();
            Restart();
            client.ResetClock();
            return NativeResult.Ok;
        }

        NativeResult ILiberaFxPreviewTarget.SetPlayback(bool playing, double playbackRate) =>
            effect ? NativeResult.Ok : NativeResult.NotReady;

        NativeResult ILiberaFxPreviewTarget.ApplyParameterDelta(byte[] json)
        {
            if (!effect) return NativeResult.NotReady;
            foreach (var instance in Instances())
            {
                var result = instance.ApplyParameterDelta(json);
                if (result != NativeResult.Ok) return result;
                var refresh = instance.RefreshPreview();
                if (refresh != NativeResult.Ok)
                    throw new InvalidOperationException("Could not refresh paused Unity preview after parameter delta: " + refresh);
            }
            return NativeResult.Ok;
        }

        // Every instance takes the same steps toward the preview time, each step one frame of the preview's world.
        internal void StepTowardTarget()
        {
            if (!effect) return;
            stepping.Clear();
            stepping.AddRange(Instances());
            var stopwatch = Stopwatch.StartNew();
            for (var steps = 0; steps < MaxCatchupStepsPerFrame; ++steps)
            {
                if (steps > 0 && stopwatch.Elapsed.TotalMilliseconds >= MaxCatchupMilliseconds) break;
                if (!world.Step(stepping, targetTime, 1.0 / 60, out var result)) break;
                if (result != NativeResult.Ok)
                {
                    var failed = stepping.Find(instance => instance && !string.IsNullOrEmpty(instance.LastError));
                    throw new InvalidOperationException("Could not advance Unity preview: " + (failed ? failed.LastError : result.ToString()));
                }
            }
        }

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
                UnityEngine.Object.DestroyImmediate(instance.gameObject);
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
            targetTime = 0;
        }

        public void Dispose()
        {
            LiberaFxLodViews.DistanceOverride = -1;
            Clear();
            world.Dispose();
            client.Dispose();
            follow = null;
        }
        [Serializable] private sealed class SignalRequest { public string nodeId; }
        [Serializable] private sealed class PreviewControl { public string type; public double[] matrices; public SignalRequest[] requests; public int tier = -1; public double distance = -1; }
    }
}
#endif
