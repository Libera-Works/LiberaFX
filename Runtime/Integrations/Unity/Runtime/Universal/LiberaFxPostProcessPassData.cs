using UnityEngine;
using UnityEngine.Rendering.RenderGraphModule;

namespace LiberaFx.Unity.Universal
{
    // What the URP Post Process compute pass needs at execution time.
    internal sealed class LiberaFxPostProcessPassData
    {
        public ComputeShader shader;
        public int kernel;
        public TextureHandle source;
        public TextureHandle output;
        public int width;
        public int height;
        public Vector4 block0;
        public Vector4 block1;
        public Vector4 block2;
        public Vector4 block3;
        public Vector4 options;
        // TODO(#112 Distortion card): becomes the camera's RG16F distortion buffer (a TextureHandle read by the
        // pass) and its inverse texel size; until then a 1x1 black texture is bound and options.y is 0.
        // A render graph texture: ComputeGraphContext binds only TextureHandles (URP 17.3, #136).
        public TextureHandle distortion;
        public Vector2 distortionInverseSize;
    }
}
