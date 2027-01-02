using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The light on one Fluid 3D (docs/design/fluid-3d-light.md, #349): the grid of the SDK module Fluid3DLight
    /// (Resources/LiberaFluid3DLight.compute), which a list of Core's fills (LiberaGpuWork), and the constants of the lit draw
    /// (Resources/LiberaFluid3DVolumeLit.shader).
    /// The first camera that draws the fluid after a step or after the light changed makes the grid; every camera reads it.
    /// A fluid without light has none of this.
    /// </summary>
    internal sealed unsafe class LiberaFluid3DLight : IDisposable
    {
        static readonly int GridTextureId = Shader.PropertyToID("_LightGrid");
        // The constants in NativeFluid3DLightPlan order.
        static readonly int[] DrawIds =
        {
            Shader.PropertyToID("_SunDirection"), Shader.PropertyToID("_Sun"), Shader.PropertyToID("_Ambient"),
            Shader.PropertyToID("_ShadowColor"), Shader.PropertyToID("_SmokeColor")
        };

        readonly LiberaFluid3DSettings settings;
        readonly LiberaFxEffect effect;
        readonly Transform owner;
        IntPtr effectLights; // Core's choice among the lights of Light Renderers; zero: the fluid takes none
        NativeFluid3DLightPlan plan;
        uint madeFrom; // the plan's version that the grid was made from; 0 after a step: the smoke moved
        RenderTexture lightGrid, embers, unwritten;

        /// <summary>Null when the settings have no light. effect: its Scene Light, when it names one, is the light.</summary>
        internal static LiberaFluid3DLight Create(LiberaFluid3DSettings settings, Transform owner)
        {
            if (settings.light.source == 0 || settings.model == 2) return null;
            var result = new LiberaFluid3DLight(settings, owner);
            return result;
        }

        LiberaFluid3DLight(LiberaFluid3DSettings settings, Transform owner)
        {
            this.settings = settings;
            this.owner = owner;
            effect = owner ? owner.GetComponentInParent<LiberaFxEffect>(true) : null;
            LiberaGpuModules.Fluid3DLight.Load(); // here, not in the first frame that is drawn
            Update(default, Matrix4x4.identity);
            if (settings.light.effectLights != 0)
            {
                LiberaGpuModules.Fluid3DLightPoints.Load();
                NativeDescriptions.Require(LiberaNative.libera_box_lights_create(out effectLights), "libera_box_lights_create");
            }
            int x = (int)plan.cells[0], y = (int)plan.cells[1], z = (int)plan.cells[2];
            lightGrid = LiberaFluid3DVolumeSource.Volume(x, y, z, "LiberaFluid3D.LightGrid");
            if (plan.embers != 0) embers = LiberaFluid3DVolumeSource.Volume(x, y, z, "LiberaFluid3D.Embers");
            // One texel: what a kernel declares and does not write.
            unwritten = LiberaFluid3DVolumeSource.Volume(1, 1, 1, "LiberaFluid3D.LightUnwritten");
        }

        void Update(NativeSceneLight scene, Matrix4x4 domainToWorld)
        {
            var native = settings.Native();
            var box = stackalloc double[16];
            for (var lane = 0; lane < 16; ++lane) box[lane] = domainToWorld[lane / 4, lane % 4];
            plan.structSize = (uint)sizeof(NativeFluid3DLightPlan);
            var near = Near(box);
            NativeDescriptions.Require(LiberaNative.libera_fluid3d_light(&native, &scene, &near, box, ref plan), "libera_fluid3d_light");
        }

        // The lights of Light Renderers that reach the box. Asking for them makes the cards of this world give theirs from their next update on.
        NativeBoxLights Near(double* box)
        {
            if (effectLights == IntPtr.Zero) return default;
            var size = stackalloc float[] { settings.domainWidth, settings.domainHeight, settings.domainDepth };
            NativeDescriptions.Require(LiberaNative.libera_box_lights_update(effectLights, LiberaFxLightCard.World(owner ? owner.gameObject : null),
                plan.embers != 0 ? LiberaFxLightCard.Play(effect) : 0, box, size, Time.realtimeSinceStartupAsDouble, out var near), "libera_box_lights_update");
            return near;
        }

        /// <summary>Every frame, also while no camera draws the fluid: else the first picture of it would have no light of a Light Renderer.</summary>
        internal void Placed(Matrix4x4 domainToWorld)
        {
            var box = stackalloc double[16];
            for (var lane = 0; lane < 16; ++lane) box[lane] = domainToWorld[lane / 4, lane % 4];
            Near(box);
        }

        internal void SmokeMoved() => madeFrom = 0;

        /// <summary>The light of now for a draw of the fluid: the grid (made again when needed) and the constants.</summary>
        internal void Bind(MaterialPropertyBlock properties, LiberaFluid3DVolumeSource volume, Matrix4x4 domainToWorld)
        {
            var scene = settings.light.source == 1 ? LiberaSceneLight.Read(effect ? effect.SceneLight : null) : default;
            Update(scene, domainToWorld);
            fixed (float* draw = plan.draw)
                for (var index = 0; index < DrawIds.Length; index++) properties.SetVector(DrawIds[index], Vector(draw, index));
            if (madeFrom != plan.version)
            {
                LiberaGpuWork.Clear(); // an exception may have left some
                fixed (NativeFluid3DLightPlan* now = &plan)
                {
                    ref var item = ref LiberaGpuWork.AddFluid3DLight(now);
                    item.fields = LiberaGpuWork.Give(volume.Fields);
                    item.heat = LiberaGpuWork.Give(volume.Heat ? volume.Heat : LiberaFluid3DVolumeSource.Black);
                    if (embers) item.embers = LiberaGpuWork.Give(embers);
                    item.grid = LiberaGpuWork.Give(lightGrid);
                    item.unread = LiberaGpuWork.Give(LiberaFluid3DVolumeSource.Black);
                    item.unwritten = LiberaGpuWork.Give(unwritten);
                    LiberaGpuWork.Run();
                }
                madeFrom = plan.version;
            }
            properties.SetTexture(GridTextureId, lightGrid);
        }

        static Vector4 Vector(float* vectors, int index) =>
            new Vector4(vectors[index * 4], vectors[index * 4 + 1], vectors[index * 4 + 2], vectors[index * 4 + 3]);

        public void Dispose()
        {
            LiberaNative.libera_box_lights_destroy(effectLights);
            effectLights = IntPtr.Zero;
            var textures = new[] { lightGrid, embers, unwritten };
            lightGrid = embers = unwritten = null;
            LiberaGpuRetirement.Retire(() =>
            {
                foreach (var texture in textures)
                {
                    if (texture) texture.Release();
                    LiberaFluid3DVolumeSource.Destroy(texture);
                }
            });
        }
    }
}
