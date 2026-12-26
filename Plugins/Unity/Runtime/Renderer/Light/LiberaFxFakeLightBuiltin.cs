using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #150 the fake lights in the Built-in pipeline: a command buffer before the transparent objects, only at a camera that sees a light.
    // Meanwhile that camera makes its depth texture and draws into a texture, because the light reads the picture and changes it.
    internal static class LiberaFxFakeLightBuiltin
    {
        const CameraEvent When = CameraEvent.BeforeForwardAlpha; // also the forward part of the deferred path

        sealed class Seen
        {
            internal CommandBuffer commands;
            internal bool forced; // forceIntoRenderTexture is ours
        }

        static readonly Dictionary<Camera, Seen> cameras = new Dictionary<Camera, Seen>();
        static readonly List<Camera> gone = new List<Camera>();

        // With the first card: nothing listens in a project without lights.
        internal static void Listen()
        {
            Camera.onPreCull -= Begin;
            Camera.onPreCull += Begin;
        }

        static void Begin(Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline) return;
            var view = LiberaFxFakeLights.Prepare(camera);
            cameras.TryGetValue(camera, out var seen);
            if (view == null)
            {
                if (seen != null) Leave(camera, seen);
                return;
            }
            if (seen == null)
            {
                Prune();
                seen = cameras[camera] = new Seen { commands = new CommandBuffer { name = "LIBERA FX Fake Lights" }, forced = !camera.forceIntoRenderTexture };
                camera.forceIntoRenderTexture = true;
                camera.AddCommandBuffer(When, seen.commands);
            }
            camera.depthTextureMode |= DepthTextureMode.Depth;
            seen.commands.Clear();
            // On the screen the camera now draws into a texture of its own; a target texture it shares with others.
            var target = camera.targetTexture;
            var pixels = camera.pixelRect;
            var part = target ? new Rect(pixels.x / target.width, pixels.y / target.height, pixels.width / target.width, pixels.height / target.height) : new Rect(0, 0, 1, 1);
            var depth = camera.actualRenderingPath == RenderingPath.DeferredShading ? BuiltinRenderTextureType.ResolvedDepth : BuiltinRenderTextureType.Depth;
            // The deferred path has one sample a pixel.
            var samples = !camera.allowMSAA || camera.actualRenderingPath != RenderingPath.Forward ? 1 : target ? target.antiAliasing : QualitySettings.antiAliasing;
            // Half floats hold also a picture of 8 bits without loss; Unity does not tell the format of the picture here.
            LiberaFxFakeLights.Record(seen.commands, view, BuiltinRenderTextureType.CameraTarget, BuiltinRenderTextureType.CameraTarget, depth,
                GraphicsFormat.R16G16B16A16_SFloat, camera.pixelWidth, camera.pixelHeight, camera.projectionMatrix, part,
                samples > 1 ? BuiltinRenderTextureType.CameraTarget : (RenderTargetIdentifier?)null);
        }

        // The depth texture stays asked for: another script may have asked for it since.
        static void Leave(Camera camera, Seen seen)
        {
            if (camera)
            {
                camera.RemoveCommandBuffer(When, seen.commands);
                if (seen.forced) camera.forceIntoRenderTexture = false;
            }
            seen.commands.Release();
            cameras.Remove(camera);
        }

        static void Prune()
        {
            gone.Clear();
            foreach (var pair in cameras)
                if (!pair.Key) gone.Add(pair.Key);
            foreach (var camera in gone) Leave(camera, cameras[camera]);
        }
    }
}
