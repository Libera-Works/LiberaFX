using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>World to clip for the generated shaders, which do not use Unity's own matrices.</summary>
    internal static class LiberaFxDrawView
    {
        /// <summary>For a draw of the camera itself. Whether a camera draws into a texture (and so upside down on Direct3D, Metal and
        /// Vulkan) is not known when the draw is set up: HDR, MSAA and a post process do it without a target texture. So the matrix is the one for
        /// the screen, and w 1 of preViewTranslation lets the shader turn it (Core/Shared/Shaders/GpuShared/UnityDrawView.lsl).</summary>
        internal static Matrix4x4 Of(Camera camera, out Vector4 preViewTranslation)
        {
            preViewTranslation = new Vector4(0, 0, 0, 1);
            return GL.GetGPUProjectionMatrix(camera.projectionMatrix, false) * camera.worldToCameraMatrix;
        }

        /// <summary>For a draw into a texture of our own.</summary>
        internal static Matrix4x4 IntoTexture(Camera camera) =>
            GL.GetGPUProjectionMatrix(camera.projectionMatrix, true) * camera.worldToCameraMatrix;
    }
}
