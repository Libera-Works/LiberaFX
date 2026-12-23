using System;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// What the Fluid 3D ray march (Resources/LiberaFluid3DVolume.shader) samples (docs/design/fluid-3d.md §5.1):
    /// two half4 3D textures over the domain box, W x H x D texels, sampled with hardware trilinear filtering.
    /// Fields: rgb velocity in metres per second along the effect axes, a density. Heat: r temperature, g smoke,
    /// b water fraction. Simulation: the textures the Copy kernel (Resources/LiberaFluid3DVolumeTexture.compute)
    /// refills from the Published buffer after every step. Asset: an engine Texture3D with the same layout; a
    /// missing Heat samples black. The asset path has no node yet; the import issue builds on <see cref="FromAsset"/>.
    /// </summary>
    internal sealed class LiberaFluid3DVolumeSource : IDisposable
    {
        internal enum SourceKind { Simulation, Asset }

        static readonly int PublishedId = Shader.PropertyToID("_Published"), FieldsId = Shader.PropertyToID("_Fields"),
            HeatId = Shader.PropertyToID("_Heat"), GridId = Shader.PropertyToID("_Grid");
        static Texture3D black;
        ComputeShader copy;
        int copyKernel;
        RenderTexture simulationFields, simulationHeat;

        internal SourceKind Kind { get; }
        internal Texture Fields { get; private set; }
        internal Texture Heat { get; private set; }
        internal int Width { get; }
        internal int Height { get; }
        internal int Depth { get; }

        LiberaFluid3DVolumeSource(SourceKind kind, int width, int height, int depth)
        {
            Kind = kind;
            Width = width;
            Height = height;
            Depth = depth;
        }

        /// <summary>The simulation's own textures, filled by <see cref="CopyFrom"/>.</summary>
        internal static LiberaFluid3DVolumeSource ForSimulation(int width, int height, int depth)
        {
            var copy = Resources.Load<ComputeShader>("LiberaFluid3DVolumeTexture");
            if (!copy) throw new InvalidOperationException("The trusted Fluid 3D volume texture copy shader is missing.");
            var source = new LiberaFluid3DVolumeSource(SourceKind.Simulation, width, height, depth) { copy = copy, copyKernel = copy.FindKernel("Copy") };
            source.simulationFields = Volume(width, height, depth, "LiberaFluid3D.VolumeFields");
            source.simulationHeat = Volume(width, height, depth, "LiberaFluid3D.VolumeHeat");
            source.Fields = source.simulationFields;
            source.Heat = source.simulationHeat;
            return source;
        }

        /// <summary>An engine 3D texture asset in the volume texture layout (heat optional).</summary>
        internal static LiberaFluid3DVolumeSource FromAsset(Texture3D fields, Texture3D heat = null)
        {
            if (!fields) throw new ArgumentNullException(nameof(fields));
            if (heat && (heat.width != fields.width || heat.height != fields.height || heat.depth != fields.depth))
                throw new ArgumentException("The Fluid 3D Heat texture must have the size of its Fields texture.");
            return new LiberaFluid3DVolumeSource(SourceKind.Asset, fields.width, fields.height, fields.depth) { Fields = fields, Heat = heat };
        }

        internal static RenderTexture Volume(int width, int height, int depth, string name)
        {
            var texture = new RenderTexture(width, height, 0, RenderTextureFormat.ARGBHalf, RenderTextureReadWrite.Linear)
            {
                dimension = TextureDimension.Tex3D, volumeDepth = depth, enableRandomWrite = true, useMipMap = false,
                filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp, name = name, hideFlags = HideFlags.DontSave
            };
            texture.Create();
            return texture;
        }

        /// <summary>Published (two float4 per cell) -> Fields and Heat.</summary>
        internal void CopyFrom(ComputeBuffer published)
        {
            if (Kind != SourceKind.Simulation || published == null || !simulationFields) return;
            copy.SetBuffer(copyKernel, PublishedId, published);
            copy.SetTexture(copyKernel, FieldsId, simulationFields);
            copy.SetTexture(copyKernel, HeatId, simulationHeat);
            copy.SetInts(GridId, Width, Height, Depth, 0);
            copy.Dispatch(copyKernel, (Width + 3) / 4, (Height + 3) / 4, (Depth + 3) / 4);
        }

        internal void Bind(MaterialPropertyBlock properties)
        {
            properties.SetTexture(FieldsId, Fields);
            properties.SetTexture(HeatId, Heat ? Heat : Black);
        }

        internal static Texture3D Black
        {
            get
            {
                if (black) return black;
                black = new Texture3D(1, 1, 1, TextureFormat.RGBAHalf, false) { hideFlags = HideFlags.DontSave, name = "LiberaFluid3D.BlackHeat" };
                black.SetPixel(0, 0, 0, Color.clear);
                black.Apply(false, true);
                return black;
            }
        }

        public void Dispose()
        {
            var fields = simulationFields;
            var heat = simulationHeat;
            simulationFields = simulationHeat = null;
            Fields = Heat = null;
            if (fields || heat)
                LiberaGpuRetirement.Retire(() =>
                {
                    if (fields) fields.Release();
                    if (heat) heat.Release();
                    Destroy(fields);
                    Destroy(heat);
                });
        }

        internal static void Destroy(UnityEngine.Object value)
        {
            if (!value) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }
    }
}
