using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #470 (docs/design/fluid-3d.md): water is drawn before every translucent thing, and the translucent LIBERA materials fade by the water in
    // front of them (Resources/LiberaWaterFade.hlsl). This is the picture they read: where the water begins and ends on the ray of
    // each pixel, half as wide and high as the camera's. One picture serves all cameras: each one that shows water fills it before it renders.
    internal static class LiberaFxWaterExtent
    {
        const float NoWater = 65504;
        static readonly int ExtentId = Shader.PropertyToID("_LiberaWaterExtent"), ReadyId = Shader.PropertyToID("_LiberaWaterReady");
        static RenderTexture texture;
        static Material material;
        static CommandBuffer commands;
        static Camera drawn; // the camera whose water is in the picture
        static int users;

        /// <summary>Whether there is water: the camera's depth picture is wanted then. Smoke and fire only use one that is there.</summary>
        internal static bool Used => users > 0;
        /// <summary>Set by the pass that asks the Universal Render Pipeline for the depth picture.</summary>
        internal static bool UniversalDepth;

        // Before the submission of the fluid: its callback has to come after ours.
        internal static void Add()
        {
            if (users++ > 0) return;
            Camera.onPreCull += Begin;
            RenderPipelineManager.beginCameraRendering += BeginScriptable;
        }

        internal static void Remove()
        {
            if (--users > 0) return;
            Camera.onPreCull -= Begin;
            RenderPipelineManager.beginCameraRendering -= BeginScriptable;
            Begin(null);
            if (texture) Destroy(texture);
            if (material) Destroy(material);
            texture = null;
            material = null;
            commands?.Release();
            commands = null;
        }

        static void BeginScriptable(ScriptableRenderContext context, Camera camera) => Begin(camera);

        static void Begin(Camera camera)
        {
            drawn = null;
            Shader.SetGlobalVector(ReadyId, Vector4.zero);
        }

        /// <summary>Whether the depth of the scene's solid things is there when this camera draws the volume.</summary>
        internal static bool AskForDepth(Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline != null) return UniversalDepth;
            camera.depthTextureMode |= DepthTextureMode.Depth;
            return true;
        }

        // How _Scene reads the camera's depth picture: distance along the view axis = x / (d + y), orthographic (d + y) * x.
        internal static Vector4 DepthRead(Camera camera, bool ready)
        {
            float near = camera.nearClipPlane, far = camera.farClipPlane;
            var reversed = SystemInfo.usesReversedZBuffer;
            var on = ready ? 1f : 0f;
            if (camera.orthographic) return reversed ? new Vector4(near - far, -far / (far - near), 1, on) : new Vector4(far - near, near / (far - near), 1, on);
            return reversed ? new Vector4(near * far / (far - near), near / (far - near), 0, on) : new Vector4(near * far / (near - far), far / (near - far), 0, on);
        }

        /// <summary>The water of one fluid; values: what its draw has set. Of two waters the last one counts.</summary>
        internal static void Draw(Camera camera, MaterialPropertyBlock values)
        {
            int width = Mathf.Max(1, (camera.pixelWidth + 1) / 2), height = Mathf.Max(1, (camera.pixelHeight + 1) / 2);
            if (!texture || texture.width < width || texture.height < height)
            {
                if (texture) Destroy(texture);
                texture = new RenderTexture(Mathf.Max(width, texture ? texture.width : 0), Mathf.Max(height, texture ? texture.height : 0), 0,
                    RenderTextureFormat.RGFloat, RenderTextureReadWrite.Linear)
                {
                    filterMode = FilterMode.Point, wrapMode = TextureWrapMode.Clamp, name = "LIBERA FX Water", hideFlags = HideFlags.DontSave
                };
                drawn = null;
            }
            if (!material) material = new Material(Resources.Load<Shader>("LiberaFluid3DExtent")) { hideFlags = HideFlags.DontSave };
            commands ??= new CommandBuffer { name = "LIBERA FX Water" };
            commands.Clear();
            commands.SetRenderTarget(texture);
            if (drawn != camera) commands.ClearRenderTarget(false, true, new Color(NoWater, NoWater, 0, 0));
            commands.SetViewport(new Rect(0, 0, width, height));
            commands.DrawProcedural(Matrix4x4.identity, material, 0, MeshTopology.Triangles, 36, 1, values);
            var active = RenderTexture.active;
            Graphics.ExecuteCommandBuffer(commands);
            RenderTexture.active = active;
            drawn = camera;
            Shader.SetGlobalTexture(ExtentId, texture);
            Shader.SetGlobalVector(ReadyId, new Vector4(1, width, height, 0));
        }

        static void Destroy(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
