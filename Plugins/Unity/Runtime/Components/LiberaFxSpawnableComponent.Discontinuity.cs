using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    public sealed partial class LiberaFxSpawnableComponent
    {
        // Owner Discontinuity (#128, docs/design/camera-views.md). An effect with an Owner Discontinuity node declares
        // four reserved Game I/O inputs: the pulse (1 on the frame a jump is published), its kind, and the owner
        // transform before and after the jump. The game reports jumps (ReportOwnerDiscontinuity, ReportOwnerJump); Core
        // also detects re-attaching, teleports and camera cuts (#139, NativeFrameInputs) and writes the inputs.
        // Reports wait until the next advance; several in one frame keep the first Previous, the latest Next and Kind.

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

        /// <summary>
        /// Reports that the owner jumped from previousLocalToWorld to newLocalToWorld (Unity world). kind is the
        /// game's own value (negative values become 0). Published before the next advance.
        /// </summary>
        public void ReportOwnerDiscontinuity(Matrix4x4 previousLocalToWorld, Matrix4x4 newLocalToWorld, int kind)
        {
            frameInputs ??= new NativeFrameInputs();
            NativeInstance.Check(frameInputs.ReportJump(previousLocalToWorld, newLocalToWorld, Math.Max(0, kind)));
        }

        /// <summary>
        /// Reports that the owner jumped since the last published frame: previous = the owner transform last
        /// published, new = the one published next. Call it after moving the GameObject.
        /// </summary>
        public void ReportOwnerJump(int kind = 0)
        {
            frameInputs ??= new NativeFrameInputs();
            NativeInstance.Check(frameInputs.ReportJump(Math.Max(0, kind)));
        }
    }
}
