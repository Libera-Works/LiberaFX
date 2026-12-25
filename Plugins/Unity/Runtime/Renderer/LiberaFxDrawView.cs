using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>World to clip for the generated shaders, which do not use Unity's own matrices.</summary>
    internal static class LiberaFxDrawView
    {
        static RenderPipelineAsset known;
        static bool highDefinition;

        /// <summary>For a draw of the camera itself. Whether a camera draws into a texture (and so upside down on Direct3D, Metal and
        /// Vulkan) is not known when the draw is set up: HDR, MSAA and a post process do it without a target texture. So the matrix is the one for
        /// the screen, and w 1 of preViewTranslation lets the shader turn it (Core/Shared/Shaders/GpuShared/UnityDrawView.lsl). The High
        /// Definition pipeline always draws into a texture and keeps the camera's values where the generated shaders do not see them.</summary>
        internal static Matrix4x4 Of(Camera camera, out Vector4 preViewTranslation)
        {
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (!ReferenceEquals(known, pipeline))
            {
                known = pipeline;
                highDefinition = pipeline && pipeline.GetType().Name.StartsWith("HD", StringComparison.Ordinal);
            }
            preViewTranslation = new Vector4(0, 0, 0, highDefinition ? 0 : 1);
            return highDefinition ? IntoTexture(camera) : GL.GetGPUProjectionMatrix(camera.projectionMatrix, false) * camera.worldToCameraMatrix;
        }

        /// <summary>For a draw into a texture of our own.</summary>
        internal static Matrix4x4 IntoTexture(Camera camera) =>
            GL.GetGPUProjectionMatrix(camera.projectionMatrix, true) * camera.worldToCameraMatrix;
    }
}
