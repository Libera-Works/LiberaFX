using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The light on one Fluid 3D (docs/design/fluid-3d-light.md, #349): the grid of the SDK module Fluid3DLight
    /// (Resources/LiberaFluid3DLight.compute) and the constants of the lit draw (Resources/LiberaFluid3DVolumeLit.shader).
    /// The first camera that draws the fluid after a step or after the light changed makes the grid; every camera reads it.
    /// A fluid without light has none of this.
    /// </summary>
    internal sealed unsafe class LiberaFluid3DLight : IDisposable
    {
        static readonly int FieldsId = Shader.PropertyToID("_Fields"), HeatId = Shader.PropertyToID("_Heat"),
            EmbersId = Shader.PropertyToID("_Embers"), EmbersOutId = Shader.PropertyToID("_EmbersOut"), GridTextureId = Shader.PropertyToID("_LightGrid");
        // The constants in NativeFluid3DLightPlan order.
        static readonly int[] GridIds =
        {
            Shader.PropertyToID("_Grid"), Shader.PropertyToID("_Domain"), Shader.PropertyToID("_LightCells"),
            Shader.PropertyToID("_LightDirection"), Shader.PropertyToID("_Look"), Shader.PropertyToID("_FireColor"), Shader.PropertyToID("_Glow")
        };
        static readonly int[] DrawIds =
        {
            Shader.PropertyToID("_SunDirection"), Shader.PropertyToID("_Sun"), Shader.PropertyToID("_Ambient"),
            Shader.PropertyToID("_ShadowColor"), Shader.PropertyToID("_SmokeColor")
        };

        readonly LiberaFluid3DSettings settings;
        readonly LiberaFxEffect effect;
        readonly int embersKernel, lightKernel;
        readonly Vector4[] grid = new Vector4[7], draw = new Vector4[5];
        ComputeShader compute;
        RenderTexture lightGrid, embers, unwritten, unwrittenGrid;
        bool smokeMoved = true;

        /// <summary>Null when the settings have no light. effect: its Fluid Light, when it names one, is the light.</summary>
        internal static LiberaFluid3DLight Create(LiberaFluid3DSettings settings, Transform owner)
        {
            if (settings.light.source == 0 || settings.model == 2) return null;
            var result = new LiberaFluid3DLight(settings, owner ? owner.GetComponentInParent<LiberaFxEffect>(true) : null);
            return result;
        }

        /// <summary>The bytes of the light grid (and of the fire's light in it), as Core counts them.</summary>
        internal static long Bytes(LiberaFluid3DSettings settings)
        {
            if (settings.light.source == 0 || settings.model == 2) return 0;
            var plan = Plan(settings, default);
            return 8L * plan.cells[0] * plan.cells[1] * plan.cells[2] * (plan.embers != 0 ? 2 : 1);
        }

        LiberaFluid3DLight(LiberaFluid3DSettings settings, LiberaFxEffect effect)
        {
            this.settings = settings;
            this.effect = effect;
            var source = Resources.Load<ComputeShader>("LiberaFluid3DLight");
            if (!source) throw new InvalidOperationException("The trusted Fluid 3D light shader is missing.");
            compute = LiberaComputeClone.Of(source);
            compute.hideFlags = HideFlags.DontSave;
            embersKernel = compute.FindKernel("Embers");
            lightKernel = compute.FindKernel("Light");
            var plan = Plan(settings, default);
            int x = (int)plan.cells[0], y = (int)plan.cells[1], z = (int)plan.cells[2];
            lightGrid = LiberaFluid3DVolumeSource.Volume(x, y, z, "LiberaFluid3D.LightGrid");
            if (plan.embers != 0) embers = LiberaFluid3DVolumeSource.Volume(x, y, z, "LiberaFluid3D.Embers");
            // One texel each: what a kernel declares and does not write.
            unwritten = LiberaFluid3DVolumeSource.Volume(1, 1, 1, "LiberaFluid3D.LightUnwritten");
            unwrittenGrid = LiberaFluid3DVolumeSource.Volume(1, 1, 1, "LiberaFluid3D.LightUnwrittenGrid");
        }

        static NativeFluid3DLightPlan Plan(LiberaFluid3DSettings settings, NativeFluid3DSceneLight scene)
        {
            var native = settings.Native();
            NativeFluid.Require(NativeFluid.libera_fluid3d_light(ref native, ref scene, out var plan), "libera_fluid3d_light");
            return plan;
        }

        internal void SmokeMoved() => smokeMoved = true;

        /// <summary>The light of now for a draw of the fluid: the grid (made again when needed) and the constants.</summary>
        internal void Bind(MaterialPropertyBlock properties, LiberaFluid3DVolumeSource volume, Matrix4x4 domainToWorld)
        {
            var scene = default(NativeFluid3DSceneLight);
            if (settings.light.source == 1)
            {
                scene = LiberaSceneLight.Read(effect ? effect.FluidLight : null);
                var towards = domainToWorld.inverse.MultiplyVector(new Vector3(scene.towards[0], scene.towards[1], scene.towards[2]));
                scene.towards[0] = towards.x;
                scene.towards[1] = towards.y;
                scene.towards[2] = towards.z;
            }
            var plan = Plan(settings, scene);
            var changed = smokeMoved;
            for (var index = 0; index < grid.Length; index++)
            {
                var value = Vector(plan.grid, index);
                if (!grid[index].Equals(value)) changed = true;
                grid[index] = value;
            }
            for (var index = 0; index < draw.Length; index++) properties.SetVector(DrawIds[index], draw[index] = Vector(plan.draw, index));
            if (changed)
            {
                for (var index = 0; index < grid.Length; index++) compute.SetVector(GridIds[index], grid[index]);
                if (embers) Dispatch(embersKernel, volume, null, embers, unwrittenGrid);
                Dispatch(lightKernel, volume, embers, unwritten, lightGrid);
                smokeMoved = false;
            }
            properties.SetTexture(GridTextureId, lightGrid);
        }

        void Dispatch(int kernel, LiberaFluid3DVolumeSource volume, Texture read, RenderTexture embersOut, RenderTexture gridOut)
        {
            compute.SetTexture(kernel, FieldsId, volume.Fields);
            compute.SetTexture(kernel, HeatId, volume.Heat ? volume.Heat : LiberaFluid3DVolumeSource.Black);
            compute.SetTexture(kernel, EmbersId, read ? read : LiberaFluid3DVolumeSource.Black);
            compute.SetTexture(kernel, EmbersOutId, embersOut);
            compute.SetTexture(kernel, GridTextureId, gridOut);
            compute.Dispatch(kernel, (lightGrid.width + 3) / 4, (lightGrid.height + 3) / 4, (lightGrid.volumeDepth + 3) / 4);
        }

        static Vector4 Vector(float* vectors, int index) =>
            new Vector4(vectors[index * 4], vectors[index * 4 + 1], vectors[index * 4 + 2], vectors[index * 4 + 3]);

        public void Dispose()
        {
            var textures = new[] { lightGrid, embers, unwritten, unwrittenGrid };
            var shader = compute;
            lightGrid = embers = unwritten = unwrittenGrid = null;
            compute = null;
            LiberaGpuRetirement.Retire(() =>
            {
                foreach (var texture in textures)
                {
                    if (texture) texture.Release();
                    LiberaFluid3DVolumeSource.Destroy(texture);
                }
                LiberaFluid3DVolumeSource.Destroy(shader);
            });
        }
    }
}
