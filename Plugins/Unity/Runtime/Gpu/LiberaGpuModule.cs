using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    /// <summary>
    /// A shader module as the executor of Core's work lists needs it (LiberaGpuWork): the names that a list gives as numbers. The shader SDK
    /// writes one for each module (Modules/*.generated.cs).
    /// </summary>
    internal sealed class LiberaGpuModule
    {
        internal sealed class Constant
        {
            internal readonly int id, offset;
            internal readonly bool isFloat;
            // What the setters take; only one of them is made. A single number needs none.
            internal readonly int[] ints;
            internal readonly Vector4[] vectors;
            internal readonly bool isArray;
            internal readonly int words;

            internal Constant(string name, bool isFloat, int offset, int bytes, bool isArray)
            {
                id = Shader.PropertyToID(name);
                this.isFloat = isFloat;
                this.offset = offset;
                this.isArray = isArray;
                words = bytes / 4;
                if (words == 1) return;
                if (isFloat) vectors = new Vector4[words / 4];
                else ints = new int[words];
            }
        }

        readonly string resource;
        readonly string[] kernelNames;
        internal string Name => resource;
        internal ComputeShader shader; // null before Load
        internal readonly int[] kernels; // of each kernel of the module, Unity's index
        internal readonly int[] slots;
        /// <summary>Of each slot what a stand-in must be (#579): b16 / B16 a buffer that is read / written, by its stride; 2 / 3 a texture, 2w / 3w one
        /// that is written; s a sampler.</summary>
        internal readonly string[] kinds;
        internal readonly Constant[] constants;
        internal readonly int constantsSize;
        // While a list is recorded: the bindings each kernel has (its first in the list, -1: none yet), and the constants set last.
        internal readonly int[] bound;
        internal readonly uint[] last;
        internal bool fresh;
        /// <summary>Of each kernel, the dispatches since the start and their thread groups along x. For tests and timings.</summary>
        internal readonly long[] dispatches, groups;
        // Where the shader comes from when it is not simply this resource of the package.
        internal Func<ComputeShader> find;

        internal LiberaGpuModule(string resource, int constantsSize, string[] kernelNames, string[] slotNames, string kinds, Constant[] constants)
        {
            this.resource = resource;
            this.kernelNames = kernelNames;
            this.constants = constants;
            this.constantsSize = constantsSize;
            kernels = new int[kernelNames.Length];
            bound = new int[kernelNames.Length];
            last = new uint[constantsSize / 4];
            dispatches = new long[kernelNames.Length];
            groups = new long[kernelNames.Length];
            slots = Array.ConvertAll(slotNames, Shader.PropertyToID);
            this.kinds = kinds.Split(' ');
        }

        /// <summary>The package's own shader, not a copy (LiberaComputeClone): only the executor uses it, and each list sets everything.</summary>
        internal ComputeShader Load()
        {
            if (shader) return shader;
            var source = find != null ? find() : Resources.Load<ComputeShader>(resource);
            if (!source) throw new InvalidOperationException("The shader " + resource + " is missing from Resources.");
            if (find == null) LiberaComputeClone.Compile(source);
            return Use(source);
        }

        /// <summary>The next lists run this shader, which has the kernels of the module.</summary>
        internal ComputeShader Use(ComputeShader source)
        {
            if (ReferenceEquals(source, shader)) return shader;
            for (var index = 0; index < kernels.Length; ++index)
            {
                if (!source.HasKernel(kernelNames[index])) throw new InvalidOperationException($"The shader {resource} has no kernel {kernelNames[index]}.");
                kernels[index] = source.FindKernel(kernelNames[index]);
            }
            return shader = source;
        }
    }

    internal static partial class LiberaGpuModules
    {
        /// <summary>By the numbers of liberafx/GpuWork.h (LIBERA_GPU_WORK_MODULE_...).</summary>
        internal static readonly LiberaGpuModule[] All;

        // Here, after the fields of every part of this class are made.
        static LiberaGpuModules()
        {
            All = new LiberaGpuModule[39]; // null: nothing in Unity asks for this module
            All[0] = ParticleSort;
            All[1] = Parameters;
            All[2] = Sprite;
            All[3] = Model;
            All[4] = Render;
            All[5] = RenderBatch;
            All[6] = PointSetParticles;
            All[7] = PointSetTopology;
            All[8] = PointSetInstall;
            All[9] = DrawBox;
            All[10] = StripBox;
            All[11] = Constraint;
            All[12] = FieldReduce;
            All[13] = FieldGather;
            All[14] = Topology;
            All[15] = TopologyCustom;
            All[16] = TopologyInterpolate;
            All[17] = TopologyRender;
            All[18] = TopologySurface;
            All[19] = Metaball;
            All[20] = ParticleBlend;
            All[21] = Reach;
            All[22] = Particle;
            All[24] = FakeLightRows;
            All[25] = TopologyJoined;
            All[26] = Mirrored;
            All[27] = ModelPlaces;
            All[32] = Fluid3D;
            All[33] = Fluid3DSurfaceEvents;
            All[34] = Fluid3DTexture;
            All[35] = Fluid;
            All[36] = Fluid3DLight;
            All[37] = Procedural;
            All[38] = Fluid3DLightPoints;
            Particle.find = LiberaFxProjectShaders.SimulationInstance;
        }
    }
}
