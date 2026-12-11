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
        private readonly PreviewRenderUtility viewport = new PreviewRenderUtility();
        private LiberaFxSpawnableAsset package;
        private LiberaFxUnityBindingAsset bindings;
        private LiberaFxSpawnableComponent effect;
        private readonly LiberaFxPreviewClient client = new LiberaFxPreviewClient();
        private double time;
        private double targetTime;
        // #109/#145: the editor's tier preview, -1 = the project's mapping. Only this preview's effect uses it, and the
        // editor sends it before a program, so the first spawns already run at it.
        private int qualityTier = -1;
        // A frame the sequence cursor could not place: ask the editor once for a fresh program (as Unreal and Godot do).
        private bool resyncWanted;
        private bool resyncSent;

        internal GameObject PreviewObject => effect ? effect.gameObject : null;
        internal bool IsSeeking => effect && !effect.IsRootFinished && effect.ElapsedTime + 1e-6 < targetTime;
        internal double TargetTime => targetTime;
        internal int QualityTier => qualityTier;

        internal LiberaFxUnityWssPreview()
        {
            var camera = viewport.camera;
            camera.transform.position = new Vector3(3, 2, -6);
            camera.transform.LookAt(Vector3.zero);
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = new Color(.13f, .13f, .13f);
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
            if (client.NeedsRestart(target, effect ? effect.ElapsedTime : 0, message.playing) &&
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
                if (control.offset == null || control.offset.Length != 3 ||
                    Array.Exists(control.offset, lane => double.IsNaN(lane) || double.IsInfinity(lane) || Math.Abs(lane) > 1000))
                    return false;
                if (effect)
                {
                    effect.transform.localPosition = new Vector3((float)control.offset[0], (float)control.offset[1], (float)control.offset[2]);
                    effect.SynchronizeOwnerTransform();
                }
                return true;
            }
            if (control?.type == "preview_quality")
            {
                // #109 editor tier preview: -1 returns to the project's quality mapping.
                if (control.tier < -1 || control.tier > 4) return false;
                qualityTier = control.tier;
                if (effect) effect.PreviewQualityTier = qualityTier;
                return true;
            }
            if (control?.type == "unity_preview_signals")
            {
                if (effect && control.requests != null)
                {
                    foreach (var req in control.requests)
                    {
                        if (req != null && !string.IsNullOrEmpty(req.nodeId))
                            effect.DispatchSignal(req.nodeId);
                    }
                }
                return true;
            }
            if (control?.type != "preview_reset") return false;
            Clear();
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
            package = ScriptableObject.CreateInstance<LiberaFxSpawnableAsset>();
            package.hideFlags = HideFlags.HideAndDontSave;
            package.SetPackageBytes(payload.AsSpan(8 + size).ToArray());
            Restart();
            client.ResetClock();
            return NativeResult.Ok;
        }

        NativeResult ILiberaFxPreviewTarget.SetPlayback(bool playing, double playbackRate) =>
            effect ? NativeResult.Ok : NativeResult.NotReady;

        NativeResult ILiberaFxPreviewTarget.ApplyParameterDelta(byte[] json)
        {
            if (!effect) return NativeResult.NotReady;
            var result = effect.ApplyParameterDelta(json);
            if (result != NativeResult.Ok) return result;
            var refresh = effect.RefreshPreview();
            if (refresh != NativeResult.Ok)
                throw new InvalidOperationException("Could not refresh paused Unity preview after parameter delta: " + refresh);
            return NativeResult.Ok;
        }

        internal void StepTowardTarget()
        {
            if (!effect || effect.IsRootFinished || effect.ElapsedTime >= targetTime)
            {
                return;
            }
            var stopwatch = Stopwatch.StartNew();
            var steps = 0;
            while (effect.ElapsedTime < targetTime && !effect.IsRootFinished)
            {
                if (steps >= MaxCatchupStepsPerFrame || steps > 0 && stopwatch.Elapsed.TotalMilliseconds >= MaxCatchupMilliseconds)
                {
                    break;
                }
                if (effect.AdvancePreview(Math.Min(targetTime, effect.ElapsedTime + 1.0 / 60)) != NativeResult.Ok)
                {
                    throw new InvalidOperationException("Could not advance Unity preview: " + effect.LastError);
                }
                ++steps;
            }
            if (!string.IsNullOrEmpty(effect.LastError))
            {
                throw new InvalidOperationException(effect.LastError);
            }
            time = effect.ElapsedTime;
        }

        internal void Draw(Rect rect)
        {
            if (Event.current.type != EventType.Repaint || !effect)
            {
                return;
            }
            StepTowardTarget();
            viewport.BeginPreview(rect, GUIStyle.none);
            viewport.Render(true);
            GUI.DrawTexture(rect, viewport.EndPreview(), ScaleMode.StretchToFill, false);
        }

        private void Restart()
        {
            DestroyEffect();
            var owner = new GameObject("LIBERA FX WSS preview") { hideFlags = HideFlags.HideAndDontSave };
            viewport.AddSingleGO(owner);
            owner.SetActive(false);
            effect = owner.AddComponent<LiberaFxSpawnableComponent>();
            effect.EffectCameraOverride = viewport.camera;
            effect.PreviewQualityTier = qualityTier;
            if (effect.ConfigureForSession(package, bindings, true) != NativeResult.Ok)
            {
                throw new InvalidOperationException("Could not configure Unity preview.");
            }
            owner.SetActive(true);
            if (effect.Play() != NativeResult.Ok)
            {
                throw new InvalidOperationException("Could not play Unity preview: " + effect.LastError);
            }
            time = 0;
        }

        private void DestroyEffect()
        {
            if (effect)
            {
                UnityEngine.Object.DestroyImmediate(effect.gameObject);
            }
            effect = null;
        }

        internal void Clear()
        {
            DestroyEffect();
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
            time = 0;
            targetTime = 0;
        }

        public void Dispose()
        {
            Clear();
            client.Dispose();
            viewport.Cleanup();
        }
        [Serializable] private sealed class SignalRequest { public string nodeId; }
        [Serializable] private sealed class PreviewControl { public string type; public double[] offset; public SignalRequest[] requests; public int tier = -1; }
    }
}
#endif
