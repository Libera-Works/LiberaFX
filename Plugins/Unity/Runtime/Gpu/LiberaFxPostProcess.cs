using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #526 (docs/design/post-process.md §3): which effects a camera sees that ask for something on the screen, and in the built-in pipeline the
    // camera's command buffer at CameraEvent.BeforeImageEffects, recorded every frame in Camera.onPreCull: it draws the render target slots
    // (LiberaFxRenderTargetDraw) and, in a world with a Controller, sets the values that the materials read (LiberaFxPostProcessValues).
    // In URP LiberaFxPostProcessFeature (assembly LiberaFx.Unity.Universal) does both.
    public static class LiberaFxPostProcess
    {
        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static readonly List<LiberaFxEffect> seen = new List<LiberaFxEffect>(); // by the camera at hand
        static readonly double[] cameraLanes = new double[16];
        static readonly double[] cameraProjection = new double[4];
        static readonly Dictionary<Camera, CommandBuffer> builtinCommands = new Dictionary<Camera, CommandBuffer>();
        static readonly List<Camera> releasedCameras = new List<Camera>();
        static bool builtinHooked;
        // An effect whose package asks for something on the screen (called when its host's ports are read).
        internal static void Register(LiberaFxEffect effect)
        {
            if (!effects.Contains(effect))
            {
                effects.Add(effect);
            }
            EnsureBuiltinHook();
        }

        // #526: what the effects that this camera draws ask of each module.
        internal static bool CollectModules(Camera camera, List<NativePostProcessModule> into)
        {
            into.Clear();
            if (!Look(camera))
            {
                return false;
            }
            foreach (var effect in seen)
            {
                effect.CollectScreenValues(cameraLanes, cameraProjection, into);
            }
            return into.Count != 0;
        }

        // #556: the places of the radial blur, for the camera of the CollectModules before.
        internal static void CollectRadialBlur(List<NativeRadialBlurPoint> into)
        {
            into.Clear();
            foreach (var effect in seen)
            {
                effect.CollectRadialBlur(cameraLanes, cameraProjection, into);
            }
        }

        // The camera in host convention, and the registered effects that it draws.
        static bool Look(Camera camera)
        {
            seen.Clear();
            if (!camera || !LiberaGpuParticleRuntime.HostProjection(camera, cameraProjection) ||
                camera.cameraType != CameraType.Game && camera.cameraType != CameraType.SceneView)
            {
                return false;
            }
            // The camera in host convention, like libera_render_graph_set_view: the unscaled camera transform,
            // row-major (Unity axes x right, y up, z forward; the host's coordinate basis converts).
            var matrix = Matrix4x4.TRS(camera.transform.position, camera.transform.rotation, Vector3.one);
            for (var row = 0; row < 4; ++row)
            {
                for (var column = 0; column < 4; ++column)
                {
                    cameraLanes[row * 4 + column] = matrix[row, column];
                }
            }
            // #124: orthographic cameras too (screen falloff and blur centre by the orthographic height).
            var cameraScene = camera.scene; // valid only for preview-scene cameras
            for (var index = effects.Count - 1; index >= 0; --index)
            {
                var effect = effects[index];
                if (!effect)
                {
                    effects.RemoveAt(index);
                    continue;
                }
                if (cameraScene.IsValid() && effect.gameObject.scene != cameraScene)
                {
                    continue;
                }
                if ((camera.cullingMask & (1 << effect.gameObject.layer)) == 0)
                {
                    continue;
                }
                if (!LiberaFxRenderViewFilter.Draws(camera, effect.RootRenderView)) // #128
                {
                    continue;
                }
                seen.Add(effect);
            }
            return seen.Count != 0;
        }

        internal static void EnsureBuiltinHook()
        {
            if (builtinHooked)
            {
                return;
            }
            builtinHooked = true;
            Camera.onPreCull += BuiltinPreCull;
        }

        // Built-in pipeline: (re)records the camera's command buffer for this frame.
        static void BuiltinPreCull(Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline != null || !camera)
            {
                return;
            }
            var controlled = LiberaFxPostProcessController.For(camera) != null;
            var slots = LiberaFxRenderTargetDraw.Prepare(camera);
            if (controlled) LiberaFxPostProcessValues.Prepare(camera, slots?.Distortion);
            else
            {
                LiberaFxPostProcessValues.Forget(camera);
                if (slots?.Distortion && Application.isPlaying) LiberaFxPostProcessController.ReportMissing(null);
            }
            var blur = controlled ? LiberaFxPostProcessValues.Blur(camera) : null;
            var active = slots != null || controlled;
            if (!builtinCommands.TryGetValue(camera, out var commands))
            {
                if (!active)
                {
                    return;
                }
                PruneCameras();
                commands = new CommandBuffer { name = "LIBERA FX" };
                camera.AddCommandBuffer(CameraEvent.BeforeImageEffects, commands);
                builtinCommands.Add(camera, commands);
            }
            commands.Clear();
            if (slots != null)
            {
                // Depth-tested slots read the camera depth texture (requested here, rendered from this frame on).
                if (slots.NeedsDepth) camera.depthTextureMode |= DepthTextureMode.Depth;
                LiberaFxRenderTargetDraw.Record(commands, slots, (camera.depthTextureMode & DepthTextureMode.Depth) != 0);
                commands.SetRenderTarget(BuiltinRenderTextureType.CameraTarget);
            }
            if (controlled)
            {
                LiberaFxPostProcessValues.Record(commands, camera, slots?.Distortion);
            }
            if (blur != null)
            {
                if (blur.NeedsDepth) camera.depthTextureMode |= DepthTextureMode.Depth;
                blur.Draw(commands, (camera.depthTextureMode & DepthTextureMode.Depth) != 0);
                commands.SetRenderTarget(BuiltinRenderTextureType.CameraTarget);
            }
        }

        static void PruneCameras()
        {
            releasedCameras.Clear();
            foreach (var pair in builtinCommands)
            {
                if (!pair.Key)
                {
                    releasedCameras.Add(pair.Key);
                    pair.Value.Release();
                }
            }
            foreach (var camera in releasedCameras)
            {
                builtinCommands.Remove(camera);
            }
        }

        // Removes the built-in command buffers from their cameras (the hook re-adds them when needed).
        public static void Release()
        {
            foreach (var pair in builtinCommands)
            {
                if (pair.Key)
                {
                    pair.Key.RemoveCommandBuffer(CameraEvent.BeforeImageEffects, pair.Value);
                }
                pair.Value.Release();
            }
            builtinCommands.Clear();
        }
    }
}
