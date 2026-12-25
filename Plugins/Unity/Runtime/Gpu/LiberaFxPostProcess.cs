using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    // #112 Post Process Screens (docs/design/post-process.md): per drawing camera, every playing effect's Screen
    // entries (libera_spawnable_host_post_process_entries) are merged once (libera_post_process_merge) into the
    // 16-float block, which the shared Shader SDK composite (Resources/LiberaPostProcess.compute, kernel
    // Composite) applies to the linear HDR scene colour with Options.x = 1 (the colour part too).
    //
    // Pipelines:
    // - Built-in: a camera command buffer at CameraEvent.BeforeImageEffects, recorded every frame in
    //   Camera.onPreCull (added automatically once an effect with Screens plays).
    // - URP: add LiberaFxPostProcessFeature (assembly LiberaFx.Unity.Universal, compiled when URP is installed)
    //   to the URP renderer; it also adds parameter 14 to the volume stack's Bloom intensity.
    // - Custom pipelines: call Merge and then Dispatch from their own pass.
    // - HDRP: not covered.
    // Bloom (parameter 14) is the engine's own bloom; the built-in pipeline has none, so it is ignored there.
    //
    // Render targets (#112, LiberaFxRenderTargetDraw): the same built-in command buffer (and URP feature) first
    // draws the renderers under Render Texture targets into their slots; the Distortion slot (consumer
    // builtin:distortion-composite) then feeds the composite (Options.y = 1), which runs even without Screens.
    public static class LiberaFxPostProcess
    {
        public const int Parameters = 16;
        public const int BloomIntensity = 14;

        public static readonly int SceneColorId = Shader.PropertyToID("_SceneColor");
        public static readonly int DistortionId = Shader.PropertyToID("_Distortion");
        public static readonly int OutputId = Shader.PropertyToID("_Output");
        public static readonly int SizeId = Shader.PropertyToID("_Size");
        public static readonly int InverseSizeId = Shader.PropertyToID("_InverseSize");
        public static readonly int Block0Id = Shader.PropertyToID("_Block0");
        public static readonly int Block1Id = Shader.PropertyToID("_Block1");
        public static readonly int Block2Id = Shader.PropertyToID("_Block2");
        public static readonly int Block3Id = Shader.PropertyToID("_Block3");
        public static readonly int OptionsId = Shader.PropertyToID("_Options");

        static readonly int SourceTempId = Shader.PropertyToID("_LiberaPostProcessSource");
        static readonly int OutputTempId = Shader.PropertyToID("_LiberaPostProcessOutput");

        static readonly List<LiberaFxEffect> effects = new List<LiberaFxEffect>();
        static readonly List<LiberaFxEffect> seen = new List<LiberaFxEffect>(); // by the camera at hand
        static readonly List<NativePostProcessEntry> entries = new List<NativePostProcessEntry>();
        static NativePostProcessEntry[] mergeBuffer = new NativePostProcessEntry[64];
        static readonly double[] cameraLanes = new double[16];
        static readonly double[] cameraProjection = new double[4];
        static readonly float[] builtinBlock = new float[Parameters];
        static readonly Vector4[] builtinRows = new Vector4[5];
        static readonly Dictionary<Camera, CommandBuffer> builtinCommands = new Dictionary<Camera, CommandBuffer>();
        static readonly List<Camera> releasedCameras = new List<Camera>();
        static bool builtinHooked;
        static ComputeShader composite;
        static int compositeKernel = -1;

        // Test and diagnostics switch: false skips every pass (the block is still merged).
        public static bool Enabled { get; set; } = true;

        // An effect whose package has Post Process Screens (called when its host's ports are read).
        internal static void Register(LiberaFxEffect effect)
        {
            if (!effects.Contains(effect))
            {
                effects.Add(effect);
            }
            EnsureBuiltinHook();
        }

        // The merged block for this camera; false (and a neutral block) when no Screen takes part.
        public static bool Merge(Camera camera, float[] block)
        {
            if (block == null || block.Length < Parameters)
            {
                return false;
            }
            Neutral(block);
            if (!Look(camera))
            {
                return false;
            }
            entries.Clear();
            foreach (var effect in seen)
            {
                effect.CollectPostProcess(cameraLanes, cameraProjection, entries);
            }
            return MergeEntries(block);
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

        static unsafe bool MergeEntries(float[] block)
        {
            if (entries.Count == 0)
            {
                return false;
            }
            if (mergeBuffer.Length < entries.Count)
            {
                mergeBuffer = new NativePostProcessEntry[Mathf.NextPowerOfTwo(entries.Count)];
            }
            entries.CopyTo(mergeBuffer);
            uint active;
            NativeResult result;
            fixed (NativePostProcessEntry* items = mergeBuffer)
            fixed (float* output = block)
            {
                result = Native.libera_post_process_merge(items, (uint)entries.Count, output, out active);
            }
            if (result != NativeResult.Ok)
            {
                Neutral(block);
                return false;
            }
            return active != 0;
        }

        // The composite's constant rows for a merged block: Block0..Block3 and Options.
        // The block's blur centre is in screen UV from the top left; the composite's UV runs from the bottom
        // left in Unity textures, so V is flipped here, and Options.z has the composite turn the V of the distortion offsets.
        public static void Constants(float[] block, bool distortion, Vector4[] rows)
        {
            rows[0] = new Vector4(block[0], block[1], block[2], block[3]);
            rows[1] = new Vector4(block[4], block[5], block[6], block[7]);
            rows[2] = new Vector4(block[8], block[9], block[10], block[11]);
            rows[3] = new Vector4(block[12], 1 - block[13], block[14], block[15]);
            rows[4] = new Vector4(1, distortion ? 1 : 0, 1, 0);
        }

        public static bool TryGetComposite(out ComputeShader shader, out int kernel)
        {
            if (!composite && SystemInfo.supportsComputeShaders)
            {
                composite = Resources.Load<ComputeShader>("LiberaPostProcess");
                compositeKernel = composite ? composite.FindKernel("Composite") : -1;
            }
            shader = composite;
            kernel = compositeKernel;
            return composite && compositeKernel >= 0;
        }

        // The camera's distortion slot as its last render drew it (RG screen UV offsets, post-process.md §1.2), and the
        // composite's inverse size for it (the slot covers the whole view at any resolution scale). False (a 1x1 black
        // texture, Options.y = 0) when nothing drew into a slot whose consumer is the distortion composite.
        public static bool TryGetDistortion(Camera camera, out RenderTargetIdentifier texture, out Vector2 inverseSize)
        {
            var distortion = LiberaFxRenderTargetDraw.Distortion(camera);
            if (distortion && camera.pixelWidth > 0 && camera.pixelHeight > 0)
            {
                texture = new RenderTargetIdentifier(distortion);
                inverseSize = new Vector2(1f / camera.pixelWidth, 1f / camera.pixelHeight);
                return true;
            }
            texture = new RenderTargetIdentifier(Texture2D.blackTexture);
            inverseSize = Vector2.one;
            return false;
        }

        // Records the composite: sceneColor (sceneWidth x sceneHeight texels, the view at its corner) into
        // output (an rgba16f random-write texture of width x height).
        public static bool Dispatch(CommandBuffer commands, Camera camera, RenderTargetIdentifier sceneColor, int sceneWidth,
            int sceneHeight, RenderTargetIdentifier output, int width, int height, float[] block, Vector4[] rows)
        {
            if (commands == null || width <= 0 || height <= 0 || sceneWidth <= 0 || sceneHeight <= 0 ||
                !TryGetComposite(out var shader, out var kernel))
            {
                return false;
            }
            var distortion = TryGetDistortion(camera, out var distortionTexture, out var distortionInverseSize);
            Constants(block, distortion, rows);
            commands.SetComputeTextureParam(shader, kernel, SceneColorId, sceneColor);
            commands.SetComputeTextureParam(shader, kernel, DistortionId, distortionTexture);
            commands.SetComputeTextureParam(shader, kernel, OutputId, output);
            commands.SetComputeIntParams(shader, SizeId, width, height, 0, 0);
            commands.SetComputeVectorParam(shader, InverseSizeId,
                new Vector4(1f / sceneWidth, 1f / sceneHeight, distortionInverseSize.x, distortionInverseSize.y));
            commands.SetComputeVectorParam(shader, Block0Id, rows[0]);
            commands.SetComputeVectorParam(shader, Block1Id, rows[1]);
            commands.SetComputeVectorParam(shader, Block2Id, rows[2]);
            commands.SetComputeVectorParam(shader, Block3Id, rows[3]);
            commands.SetComputeVectorParam(shader, OptionsId, rows[4]);
            commands.DispatchCompute(shader, kernel, (width + 7) / 8, (height + 7) / 8, 1);
            return true;
        }

        static void Neutral(float[] block)
        {
            for (var lane = 0; lane < Parameters; ++lane)
            {
                block[lane] = 0;
            }
            block[12] = 0.5f;
            block[13] = 0.5f;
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

        // Built-in pipeline: (re)records the camera's command buffer for this frame: the render target slots, then the
        // composite for the block and the distortion slot.
        static void BuiltinPreCull(Camera camera)
        {
            if (GraphicsSettings.currentRenderPipeline != null || !camera)
            {
                return;
            }
            // #526: with a Controller the materials on the camera change the screen, and this pass stays quiet.
            var controlled = LiberaFxPostProcessController.For(camera) != null;
            var screens = Enabled && !controlled && Merge(camera, builtinBlock);
            var slots = LiberaFxRenderTargetDraw.Prepare(camera);
            if (controlled) LiberaFxPostProcessValues.Prepare(camera, slots?.Distortion);
            else LiberaFxPostProcessValues.Forget(camera);
            var composite = Enabled && !controlled && (screens || slots?.Distortion != null) && TryGetComposite(out _, out _);
            var active = composite || slots != null || controlled;
            if (!builtinCommands.TryGetValue(camera, out var commands))
            {
                if (!active)
                {
                    return;
                }
                PruneCameras();
                commands = new CommandBuffer { name = "LIBERA FX Post Process" };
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
            if (composite)
            {
                RecordBuiltin(commands, camera);
            }
        }

        // Copies the camera target to a temporary, runs the composite into an rgba16f random-write texture and
        // copies it back. Assumes the camera covers its whole target (pixelRect at the origin).
        static void RecordBuiltin(CommandBuffer commands, Camera camera)
        {
            var width = camera.pixelWidth;
            var height = camera.pixelHeight;
            if (width <= 0 || height <= 0)
            {
                return;
            }
            commands.GetTemporaryRT(SourceTempId, new RenderTextureDescriptor(width, height, GraphicsFormat.R16G16B16A16_SFloat, 0),
                FilterMode.Bilinear);
            var outputDescriptor = new RenderTextureDescriptor(width, height, GraphicsFormat.R16G16B16A16_SFloat, 0)
            {
                enableRandomWrite = true
            };
            commands.GetTemporaryRT(OutputTempId, outputDescriptor, FilterMode.Bilinear);
            commands.Blit(BuiltinRenderTextureType.CameraTarget, SourceTempId);
            Dispatch(commands, camera, SourceTempId, width, height, OutputTempId, width, height, builtinBlock, builtinRows);
            commands.Blit(OutputTempId, BuiltinRenderTextureType.CameraTarget);
            commands.ReleaseTemporaryRT(OutputTempId);
            commands.ReleaseTemporaryRT(SourceTempId);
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
