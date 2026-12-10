using System;
using UnityEngine;
using UnityEngine.Experimental.Rendering;
using UnityEngine.Rendering;
using UnityEngine.Rendering.RenderGraphModule;
using UnityEngine.Rendering.RenderGraphModule.Util;
using UnityEngine.Rendering.Universal;

namespace LiberaFx.Unity.Universal
{
    // #112 Post Process composite in URP (Render Graph): before URP's post-processing (tone mapping, bloom), the
    // camera colour goes through the shared composite into an rgba16f random-write texture, which is blitted
    // back into the camera colour. The camera's Distortion slot (LiberaFxRenderTargetPass) is imported and read.
    internal sealed class LiberaFxPostProcessPass : ScriptableRenderPass, IDisposable
    {
        const string PassName = "LIBERA FX Post Process";
        readonly float[] block = new float[LiberaFxPostProcess.Parameters];
        readonly Vector4[] rows = new Vector4[5];
        RenderTexture distortion, importedSource;
        RTHandle imported;

        public LiberaFxPostProcessPass()
        {
            renderPassEvent = RenderPassEvent.BeforeRenderingPostProcessing;
            requiresIntermediateTexture = true;
            profilingSampler = new ProfilingSampler(PassName);
        }

        public float BloomDelta => block[LiberaFxPostProcess.BloomIntensity];

        // Merges every effect's Screens for this camera (false when none takes part) and keeps the camera's drawn
        // Distortion slot (null when nothing drew into it).
        public bool Prepare(Camera camera, RenderTexture distortionSlot)
        {
            distortion = distortionSlot;
            return LiberaFxPostProcess.Merge(camera, block);
        }

        public override void RecordRenderGraph(RenderGraph renderGraph, ContextContainer frameData)
        {
            if (!LiberaFxPostProcess.TryGetComposite(out var shader, out var kernel))
            {
                return;
            }
            var resources = frameData.Get<UniversalResourceData>();
            if (resources.isActiveTargetBackBuffer)
            {
                return;
            }
            var cameraData = frameData.Get<UniversalCameraData>();
            var source = resources.activeColorTexture;
            var descriptor = cameraData.cameraTargetDescriptor;
            descriptor.graphicsFormat = GraphicsFormat.R16G16B16A16_SFloat;
            descriptor.depthBufferBits = 0;
            descriptor.msaaSamples = 1;
            descriptor.enableRandomWrite = true;
            if (descriptor.width <= 0 || descriptor.height <= 0)
            {
                return;
            }
            var output = UniversalRenderer.CreateRenderGraphTexture(renderGraph, descriptor, PassName, false);
            var hasDistortion = distortion != null;
            LiberaFxPostProcess.Constants(block, hasDistortion, rows);
            using (var builder = renderGraph.AddComputePass<LiberaFxPostProcessPassData>(PassName, out var data, profilingSampler))
            {
                data.shader = shader;
                data.kernel = kernel;
                data.source = source;
                data.output = output;
                data.width = descriptor.width;
                data.height = descriptor.height;
                data.block0 = rows[0];
                data.block1 = rows[1];
                data.block2 = rows[2];
                data.block3 = rows[3];
                data.options = rows[4];
                // The slot covers the whole view at its own resolution: composite pixels map to it by the view size.
                data.distortion = hasDistortion ? renderGraph.ImportTexture(Import(distortion)) : renderGraph.defaultResources.blackTexture;
                data.distortionInverseSize = hasDistortion ? new Vector2(1f / descriptor.width, 1f / descriptor.height) : Vector2.one;
                builder.UseTexture(source, AccessFlags.Read);
                builder.UseTexture(data.distortion, AccessFlags.Read);
                builder.UseTexture(output, AccessFlags.Write);
                builder.SetRenderFunc<LiberaFxPostProcessPassData>(Execute);
            }
            renderGraph.AddBlitPass(output, source, Vector2.one, Vector2.zero, passName: PassName + " Copy");
            distortion = null;
        }

        // One RTHandle for the slot texture, replaced when the texture changes (resize, rebinding).
        RTHandle Import(RenderTexture texture)
        {
            if (imported == null || importedSource != texture)
            {
                imported?.Release();
                imported = RTHandles.Alloc(texture);
                importedSource = texture;
            }
            return imported;
        }

        public void Dispose()
        {
            imported?.Release();
            imported = null;
            importedSource = null;
        }

        static void Execute(LiberaFxPostProcessPassData data, ComputeGraphContext context)
        {
            var commands = context.cmd;
            commands.SetComputeTextureParam(data.shader, data.kernel, LiberaFxPostProcess.SceneColorId, data.source);
            commands.SetComputeTextureParam(data.shader, data.kernel, LiberaFxPostProcess.DistortionId, data.distortion);
            commands.SetComputeTextureParam(data.shader, data.kernel, LiberaFxPostProcess.OutputId, data.output);
            commands.SetComputeIntParams(data.shader, LiberaFxPostProcess.SizeId, data.width, data.height, 0, 0);
            commands.SetComputeVectorParam(data.shader, LiberaFxPostProcess.InverseSizeId,
                new Vector4(1f / data.width, 1f / data.height, data.distortionInverseSize.x, data.distortionInverseSize.y));
            commands.SetComputeVectorParam(data.shader, LiberaFxPostProcess.Block0Id, data.block0);
            commands.SetComputeVectorParam(data.shader, LiberaFxPostProcess.Block1Id, data.block1);
            commands.SetComputeVectorParam(data.shader, LiberaFxPostProcess.Block2Id, data.block2);
            commands.SetComputeVectorParam(data.shader, LiberaFxPostProcess.Block3Id, data.block3);
            commands.SetComputeVectorParam(data.shader, LiberaFxPostProcess.OptionsId, data.options);
            commands.DispatchCompute(data.shader, data.kernel, (data.width + 7) / 8, (data.height + 7) / 8, 1);
        }
    }
}
