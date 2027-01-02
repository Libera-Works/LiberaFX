using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>The unit quad of a sprite. It goes with the last that uses it: who makes it has one use, each Lease is one more, each Dispose one less.</summary>
    internal sealed class LiberaFxSpriteQuad : IDisposable
    {
        private Mesh made;
        private int uses = 1;
        /// <summary>Play has ended: no frame comes in which Unity would destroy something later.</summary>
        internal static bool PlayEnded;

        internal Mesh Mesh => made ? made : made = Make();

        internal LiberaFxSpriteQuad Lease()
        {
            if (uses == 0) throw new ObjectDisposedException(nameof(LiberaFxSpriteQuad));
            ++uses;
            return this;
        }

        public void Dispose()
        {
            if (uses == 0 || --uses != 0 || !made) return;
            if (Application.isPlaying && !PlayEnded) UnityEngine.Object.Destroy(made);
            else UnityEngine.Object.DestroyImmediate(made);
        }

        // Corners at +-0.5 in x/y, uv (0,0) bottom left. Its front is the side that shows the picture unmirrored: -z in Unity, as
        // Unity's own quad (#342; a one-sided material culled it before).
        private static Mesh Make()
        {
            var mesh = new Mesh { name = "Libera FX sprite quad", hideFlags = HideFlags.DontSave };
            mesh.vertices = new[] { new Vector3(-.5f, -.5f), new Vector3(.5f, -.5f), new Vector3(.5f, .5f), new Vector3(-.5f, .5f) };
            mesh.uv = new[] { new Vector2(0, 0), new Vector2(1, 0), new Vector2(1, 1), new Vector2(0, 1) };
            mesh.normals = new[] { Vector3.back, Vector3.back, Vector3.back, Vector3.back };
            mesh.triangles = new[] { 0, 2, 1, 0, 3, 2 };
            mesh.UploadMeshData(false);
            return mesh;
        }
    }
}
