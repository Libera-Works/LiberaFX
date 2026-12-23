using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // What verification and tooling read from one model draw of a render scope: a direct render node, or a
    // CPU Model Renderer (a Direct Draw model card is a one-particle CPU model renderer). For a CPU model
    // the transform is its first live particle's and the submissions are those of every live particle.
    internal interface ILiberaFxDrawInspection
    {
        // The Direct Draw or CPU Particle (not the renderer in it: several may share this id).
        string nodeId { get; }
        // Unity world matrix of the draw.
        Matrix4x4 worldMatrix { get; }
        // Effect-space placement (before the coordinate basis).
        Vector3 LocalPosition { get; }
        Vector3 LocalScale { get; }
        Quaternion LocalRotation { get; }
        IReadOnlyList<LiberaFxRenderSubmission> Submissions { get; }
    }
}
