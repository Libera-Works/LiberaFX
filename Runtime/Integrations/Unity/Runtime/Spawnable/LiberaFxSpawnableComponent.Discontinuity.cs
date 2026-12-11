using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxSpawnableComponent
    {
        // Owner Discontinuity (#128, docs/design/camera-views.md). An effect with an Owner Discontinuity node declares
        // four reserved Game I/O inputs: the pulse (1 on the frame a jump is published), its kind, and the owner
        // transform before and after the jump (Matrix lanes in effect space, like __LFX_CAMERA). The game reports jumps
        // (ReportOwnerDiscontinuity, ReportOwnerJump); the glue also detects re-attaching, teleports and camera cuts.
        // Reports wait until the next advance; several in one frame keep the first Previous, the latest Next and Kind.
        private const string DiscontinuityProperty = "__LFX_DISCONTINUITY";
        private const string DiscontinuityKindProperty = "__LFX_DISCONTINUITY_KIND";
        private const string DiscontinuityPreviousProperty = "__LFX_DISCONTINUITY_PREVIOUS";
        private const string DiscontinuityNextProperty = "__LFX_DISCONTINUITY_NEXT";

        /// <summary>Kinds the glue reports itself; the game's own kinds are 0 or more.</summary>
        public const int DiscontinuityKindReattach = -1, DiscontinuityKindTeleport = -2, DiscontinuityKindCameraCut = -3;

        [Header("Owner Discontinuity")]
        [Tooltip("Report a discontinuity (kind -1) when this GameObject's parent changes.")]
        public bool detectReattach = true;

        [Tooltip("Report a discontinuity (kind -2) when the owner moves farther than this in one frame (metres, 0 = off).")]
        [Min(0)]
        public float teleportDistance;

        [Tooltip("Report a discontinuity (kind -3) when the Game view camera cuts (see Camera Cut Distance).")]
        public bool detectCameraCut = true;

        private bool discontinuityPort, discontinuityKindPort, discontinuityPreviousPort, discontinuityNextPort;
        private bool discontinuityPending, discontinuityPrimed, discontinuityPulse;
        private Matrix4x4 pendingPrevious, pendingNext;
        private int pendingKind, discontinuityFrame = -1;
        private Transform lastOwnerParent;
        private Matrix4x4 lastOwnerTransform;
        private bool lastOwnerKnown;
        private Camera lastCutCamera;
        private bool lastCutCameraKnown;
        private Matrix4x4 lastCutCameraTransform;
        private readonly double[] discontinuityScalar = new double[1];

        private bool HasDiscontinuityPorts =>
            discontinuityPort || discontinuityKindPort || discontinuityPreviousPort || discontinuityNextPort;

        /// <summary>
        /// Reports that the owner jumped from previousLocalToWorld to newLocalToWorld (Unity world). kind is the
        /// game's own value (negative values become 0). Published before the next advance.
        /// </summary>
        public void ReportOwnerDiscontinuity(Matrix4x4 previousLocalToWorld, Matrix4x4 newLocalToWorld, int kind)
        {
            QueueOwnerDiscontinuity(previousLocalToWorld, newLocalToWorld, Math.Max(0, kind));
        }

        /// <summary>
        /// Reports that the owner jumped since the last published frame: previous = the owner transform last
        /// published, new = the current one. Call it after moving the GameObject.
        /// </summary>
        public void ReportOwnerJump(int kind = 0)
        {
            var current = transform.localToWorldMatrix;
            ReportOwnerDiscontinuity(lastOwnerKnown ? lastOwnerTransform : current, current, kind);
        }

        private void QueueOwnerDiscontinuity(Matrix4x4 previous, Matrix4x4 next, int kind)
        {
            if (!discontinuityPending) pendingPrevious = previous;
            pendingNext = next;
            pendingKind = kind;
            discontinuityPending = true;
        }

        // Called while binding the package's ports (BindCurrentCamera, on Play): forgets the last playback's state.
        private void ResetOwnerDiscontinuity()
        {
            discontinuityPort = discontinuityKindPort = discontinuityPreviousPort = discontinuityNextPort = false;
            discontinuityPending = discontinuityPrimed = discontinuityPulse = false;
            discontinuityFrame = -1;
            lastOwnerKnown = false;
            lastOwnerParent = null;
            lastCutCamera = null;
            lastCutCameraKnown = false;
        }

        private bool BindDiscontinuityPort(string name)
        {
            switch (name)
            {
                case DiscontinuityProperty: discontinuityPort = true; return true;
                case DiscontinuityKindProperty: discontinuityKindPort = true; return true;
                case DiscontinuityPreviousProperty: discontinuityPreviousPort = true; return true;
                case DiscontinuityNextProperty: discontinuityNextPort = true; return true;
                default: return false;
            }
        }

        // Before every advance: detects this frame's jumps once, then publishes the pulse and a pending report.
        private NativeResult PublishOwnerDiscontinuity(NativeSpawnableHost current)
        {
            if (!HasDiscontinuityPorts)
            {
                return NativeResult.Ok;
            }
            var frame = Time.frameCount;
            // A frame published twice (a shared step that falls back to a direct advance) keeps its pulse.
            if (frame != discontinuityFrame || manualPreviewTime)
            {
                discontinuityFrame = frame;
                discontinuityPulse = false;
                DetectOwnerDiscontinuity(current);
            }
            NativeResult result;
            if (discontinuityPending)
            {
                if (discontinuityKindPort)
                {
                    discontinuityScalar[0] = pendingKind;
                    result = current.SetGameProperty(DiscontinuityKindProperty, discontinuityScalar);
                    if (result != NativeResult.Ok) return result;
                }
                // The frame's first report keeps its Previous.
                if (discontinuityPreviousPort && !discontinuityPulse)
                {
                    result = current.SetGameProperty(DiscontinuityPreviousProperty, EffectTransformLanes(current, pendingPrevious));
                    if (result != NativeResult.Ok) return result;
                }
                if (discontinuityNextPort)
                {
                    result = current.SetGameProperty(DiscontinuityNextProperty, EffectTransformLanes(current, pendingNext));
                    if (result != NativeResult.Ok) return result;
                }
                discontinuityPending = false;
                discontinuityPulse = true;
            }
            if (!discontinuityPort)
            {
                return NativeResult.Ok;
            }
            discontinuityScalar[0] = discontinuityPulse ? 1 : 0;
            return current.SetGameProperty(DiscontinuityProperty, discontinuityScalar);
        }

        // Re-attach (-1), teleport (-2) and camera cut (-3), measured against the last published frame. The first
        // frame of a playback only records the state.
        private void DetectOwnerDiscontinuity(NativeSpawnableHost current)
        {
            var owner = transform.localToWorldMatrix;
            var parent = transform.parent;
            var camera = ResolveView("Game");
            var cameraTransform = camera ? CameraTransform(camera) : Matrix4x4.identity;
            if (discontinuityPrimed)
            {
                var metres = current.CoordinateBasis.unitsPerMetre > 0 ? current.CoordinateBasis.unitsPerMetre : 1;
                if (detectReattach && parent != lastOwnerParent)
                {
                    QueueOwnerDiscontinuity(lastOwnerTransform, owner, DiscontinuityKindReattach);
                }
                else if (teleportDistance > 0 &&
                         ((Vector3)owner.GetColumn(3) - (Vector3)lastOwnerTransform.GetColumn(3)).magnitude / metres > teleportDistance)
                {
                    QueueOwnerDiscontinuity(lastOwnerTransform, owner, DiscontinuityKindTeleport);
                }
                // The same cut rule as __LFX_CAMERA_CUT for the Game view.
                if (detectCameraCut && camera && lastCutCameraKnown &&
                    IsCameraCut(lastCutCamera, lastCutCameraTransform.GetColumn(3), camera, metres))
                {
                    QueueOwnerDiscontinuity(lastCutCameraTransform, cameraTransform, DiscontinuityKindCameraCut);
                }
            }
            discontinuityPrimed = true;
            lastOwnerParent = parent;
            lastOwnerTransform = owner;
            lastOwnerKnown = true;
            lastCutCamera = camera;
            lastCutCameraKnown = camera != null;
            lastCutCameraTransform = cameraTransform;
        }
    }
}
