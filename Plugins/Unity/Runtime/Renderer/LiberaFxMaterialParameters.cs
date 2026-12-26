using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using UnityEngine;

namespace LiberaFx.Unity
{
    // LiberaMaterialParameterBlock (Renderer.h): four channels of a draw's parameters.
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeMaterialParameterBlock
    {
        public uint channel;
        public int offset; // the first of its four floats in the Render Graph's output row; -1: value for every instance
        public fixed float value[4];
        public uint use; // Use*
        internal const uint UseWorldOffset = 1, UseWorldDirection = 2, UseAnimation = 3; // LIBERA_MATERIAL_PARAMETER_*
    }

    // LiberaMaterialParameterPass and LiberaMaterialParameterConstants (Draw.h): Core fills the kernel's constants (#574).
    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeMaterialParameterPass
    {
        public uint structSize, particles, outputStride, parts, partMajor, ordered;
        public int colorOffset;
        public fixed float effectToHost[9];
    }

    [StructLayout(LayoutKind.Sequential)]
    internal unsafe struct NativeMaterialParameterConstants
    {
        public const int MaxBlocks = 36;
        public uint capacity, outputStride, blocks, first;
        public fixed uint info[4];
        public fixed int offsets[MaxBlocks];
        public fixed float values[MaxBlocks * 4];
    }

    // #300 stage 6 (docs/design/shared-materials.md §4.1): the material parameters a Sprite or Model Renderer gives every
    // instance, as Core describes them. Null for a renderer without any: nothing is written or bound for it. A material reads
    // them through LiberaParams/Parameters.hlsl (the buffer _LiberaParameters and _LiberaParameterLayout).
    internal sealed class LiberaFxMaterialParameters
    {
        internal static readonly int BufferId = Shader.PropertyToID("_LiberaParameters"), LayoutId = Shader.PropertyToID("_LiberaParameterLayout"),
            ModelInstancesId = Shader.PropertyToID("_LiberaModelInstances"); // #403 (ModelSpace.hlsl): the expanded copies' transforms
        /// <summary>The UV channel (TexCoord index) an expanded model's copies carry their row in (Parameters.hlsl, the sub graphs).</summary>
        internal const int RowChannel = 6;
        internal readonly int firstChannel;
        internal readonly int[] offsets;
        internal readonly Vector4[] values;
        internal readonly NativeMaterialParameterBlock[] blocks; // as Core gave them

        private LiberaFxMaterialParameters(NativeMaterialParameterBlock[] blocks)
        {
            this.blocks = blocks;
            firstChannel = (int)blocks[0].channel;
            offsets = new int[blocks.Length];
            values = new Vector4[blocks.Length];
        }

        internal static LiberaFxMaterialParameters Read(NativeRenderDescription description, uint draw) =>
            Of(description.Values<NativeMaterialParameterBlock>(draw, NativeDescriptions.ListMaterialParameters),
                block => description.ListString(draw, NativeDescriptions.ListMaterialParameters, block, 0));

        internal static LiberaFxMaterialParameters Read(NativeGpuPayload payload, uint program, uint renderer) =>
            Of(payload.Values<NativeMaterialParameterBlock>(NativeDescriptions.ValuesRendererMaterialParameters, program, renderer),
                block => payload.String(NativeDescriptions.StringRendererMaterialParameter, program, renderer, block));

        private static unsafe LiberaFxMaterialParameters Of(NativeMaterialParameterBlock[] blocks, Func<uint, string> name)
        {
            if (blocks.Length == 0) return null;
            var result = new LiberaFxMaterialParameters(blocks);
            for (var index = 0; index < blocks.Length; ++index)
            {
                var block = blocks[index];
                result.offsets[index] = block.offset;
                result.values[index] = new Vector4(block.value[0], block.value[1], block.value[2], block.value[3]);
#if UNITY_EDITOR
                LiberaFxMaterialParameterFiles.Require(name((uint)index), (int)block.channel);
#endif
            }
            return result;
        }

        // Unity does not say which buffers a shader declares (Material.HasBuffer is true only after SetBuffer), so a draw that
        // passes parameters always binds them. A model's colour in an effect that passes none needs this mark: a hidden
        // property of the shader (Shader Graph: a Float property with this reference name).
        private static readonly int MarkId = Shader.PropertyToID("_LiberaReadsParameters");

        internal static bool Marked(Material material) => material && material.HasProperty(MarkId);

        internal static bool Marked(IReadOnlyList<Material> materials)
        {
            for (var index = 0; index < (materials?.Count ?? 0); ++index)
                if (Marked(materials[index])) return true;
            return false;
        }

        /// <summary>For messages only: the shader is marked or, in the editor, its files include a parameter list.</summary>
        internal static bool Reads(Material material)
        {
            if (!material) return false;
#if UNITY_EDITOR
            return Marked(material) || LiberaFxMaterialParameterFiles.IncludedBy(material.shader, LiberaFxMaterialParameterFiles.ParameterReader);
#else
            return Marked(material);
#endif
        }

        private static readonly HashSet<string> unread = new HashSet<string>(StringComparer.Ordinal);

        /// <summary>The editor says once per shader that a renderer passes parameters to a material that reads none.</summary>
        internal static void WarnUnread(LiberaFxMaterialParameters parameters, IReadOnlyList<Material> materials, string renderer)
        {
#if UNITY_EDITOR
            if (parameters == null || materials == null || materials.Count == 0 || !materials[0]) return;
            foreach (var material in materials) if (Reads(material)) return;
            if (unread.Add(materials[0].shader.name))
                Debug.LogWarning("LiberaFX: " + renderer + " passes material parameters, but the shader '" + materials[0].shader.name +
                    "' reads none (LIBERA_PARAMETER, or the sub graph Libera Parameter).", materials[0]);
#endif
        }

        /// <summary>#403 The editor says once per shader that a material reads the particle's transform without the mark, in an effect that
        /// passes no parameters: the copies then have no row, and the functions of ModelSpace.hlsl see the world.</summary>
        internal static void WarnUnmarked(IReadOnlyList<Material> materials, string renderer)
        {
#if UNITY_EDITOR
            for (var index = 0; index < (materials?.Count ?? 0); ++index)
            {
                var shader = materials[index] ? materials[index].shader : null;
                if (LiberaFxMaterialParameterFiles.IncludedBy(shader, LiberaFxMaterialParameterFiles.ModelSpace) && unmarked.Add(shader.name))
                    Debug.LogWarning("LiberaFX: " + renderer + " draws with the shader '" + shader.name + "', which reads the particle's transform (ModelSpace.hlsl), " +
                        "but LIBERA FX is not told so and it gets the world's. Give the shader a hidden Float property named _LiberaReadsParameters.", materials[index]);
            }
#endif
        }

        private static readonly HashSet<string> unmarked = new HashSet<string>(StringComparer.Ordinal);

        // What every shader reads where no draw binds parameters (a mesh without LIBERA FX, an effect without parameters): no
        // blocks, so each parameter is its default. Global, so those draws cost nothing; Direct3D 12 skips a draw whose
        // declared buffer is unbound.
        private static ComputeBuffer none;
        // LIBERA's own shaders declare the rows of a Procedural Material's program, also where a model or a ribbon has none.
        private static readonly int ProgramRowsId = Shader.PropertyToID("_Rows");

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
#if UNITY_EDITOR
        [UnityEditor.InitializeOnLoadMethod]
#endif
        private static void BindNone()
        {
            if (!SystemInfo.supportsComputeShaders) return;
            if (none == null)
            {
                none = new ComputeBuffer(1, 16);
                none.SetData(new Vector4[1]);
                Application.quitting += Release;
#if UNITY_EDITOR
                UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Release;
                UnityEditor.EditorApplication.quitting += Release;
#endif
            }
            Shader.SetGlobalBuffer(BufferId, none);
            Shader.SetGlobalBuffer(ModelInstancesId, none);
            Shader.SetGlobalBuffer(ProgramRowsId, none);
            Shader.SetGlobalVector(LayoutId, Vector4.zero);
        }

        private static void Release()
        {
#if UNITY_EDITOR
            // Leaving Play raises Application.quitting too, and edit-mode draws still read the stand-in.
            if (UnityEditor.EditorApplication.isPlaying) return;
#endif
            none?.Release();
            none = null;
        }
    }

    // One draw's (or batch's) instance values: _LiberaParameters, written by the gpu-instance-parameters kernel after the
    // instance kernel, or row by row on the CPU path. A model that is not drawn by procedural instancing has the Render Graph
    // colour as its first block, because its material has no other place to read it from.
    internal sealed class LiberaFxParameterRows : IDisposable
    {
        private static readonly int OutputsId = Shader.PropertyToID("_Outputs"), OrderId = Shader.PropertyToID("_Order"),
            ChannelsId = Shader.PropertyToID("_Channels"), CapacityId = Shader.PropertyToID("_Capacity"),
            OutputStrideId = Shader.PropertyToID("_OutputStride"), BlocksId = Shader.PropertyToID("_Blocks"),
            BaseId = Shader.PropertyToID("_Base"), InfoId = Shader.PropertyToID("_Info"), OffsetsId = Shader.PropertyToID("_Offsets"),
            ValuesId = Shader.PropertyToID("_Values");
        private const int MaxBlocks = NativeMaterialParameterConstants.MaxBlocks;
        private const int AnimationLane = 2; // #351: Core's kLbVertexAnimationLane
        // What SetInts and SetVectorArray take; filled and handed over in one call of Write.
        private static readonly int[] offsetConstants = new int[MaxBlocks];
        private static readonly Vector4[] valueConstants = new Vector4[MaxBlocks];
        private readonly NativeMaterialParameterBlock[] blocks;
        private readonly int colorSlot;
        private readonly int offsetBlock = -1, directionBlock = -1; // #375 (docs/design/material-axes.md) the two world ports
        private readonly Vector4[] axes = new Vector4[3];
        private readonly int firstChannel, count;
        private readonly int[] offsets;
        private readonly Vector4[] values = new Vector4[MaxBlocks];
        private ComputeShader shader;
        private int kernel;
        private bool written; // the shader has the offsets and values
        private ComputeBuffer buffer, noOrder;
        private Vector4[] rows = Array.Empty<Vector4>();

        internal ComputeBuffer Buffer => buffer;

        /// <param name="colorSlot">The Render Graph output row's colour for a model without procedural instancing, else -1.</param>
        internal LiberaFxParameterRows(LiberaFxMaterialParameters parameters, int colorSlot = -1)
        {
            var color = colorSlot >= 0 ? 1 : 0;
            count = (parameters?.offsets.Length ?? 0) + color;
            firstChannel = parameters?.firstChannel ?? 4;
            blocks = parameters?.blocks ?? Array.Empty<NativeMaterialParameterBlock>();
            this.colorSlot = colorSlot;
            if (count == 0 || count > MaxBlocks) throw new InvalidOperationException("Invalid material parameter block count.");
            offsets = new int[count];
            if (color == 1)
            {
                offsets[0] = colorSlot;
                values[0] = Vector4.one;
            }
            for (var index = color; index < count; ++index)
            {
                offsets[index] = parameters.offsets[index - color];
                values[index] = parameters.values[index - color];
                var use = blocks[index - color].use;
                if (use == NativeMaterialParameterBlock.UseWorldOffset) offsetBlock = index;
                else if (use == NativeMaterialParameterBlock.UseWorldDirection) directionBlock = index;
                else if (use == NativeMaterialParameterBlock.UseAnimation) AnimationBlock = index;
            }
        }

        /// <summary>#351: the block with the place in the Vertex Animation (z, 0 to 1); -1: the model does not move.</summary>
        internal int AnimationBlock { get; } = -1;

        /// <summary>World Offset's place in the Render Graph's output row (metres, effect axes); -1: not passed.</summary>
        internal int WorldOffsetSlot => offsetBlock < 0 ? -1 : offsets[offsetBlock];

        // The world ports are in the effect's axes and metres; a material gets Unity's (as Core's EffectToHost).
        private void SetAxes(Matrix4x4 effectToWorld)
        {
            var units = LiberaFxDrawSort.UnitsPerMetre(effectToWorld);
            for (var row = 0; row < 3; ++row)
                axes[row] = new Vector4(effectToWorld[row, 0] / units, effectToWorld[row, 1] / units, effectToWorld[row, 2] / units, units);
        }

        private unsafe NativeMaterialParameterConstants Constants(int stride, bool ordered, int particles, int parts, bool partMajor,
            Matrix4x4 effectToWorld)
        {
            var pass = new NativeMaterialParameterPass
            {
                structSize = (uint)sizeof(NativeMaterialParameterPass), particles = (uint)particles, outputStride = (uint)stride,
                parts = (uint)parts, partMajor = partMajor ? 1u : 0u, ordered = ordered ? 1u : 0u, colorOffset = colorSlot >= 0 ? colorSlot : -1
            };
            for (var row = 0; row < 3; ++row)
                for (var column = 0; column < 3; ++column) pass.effectToHost[row * 3 + column] = effectToWorld[row, column];
            NativeMaterialParameterConstants constants;
            int result;
            fixed (NativeMaterialParameterBlock* from = blocks)
                result = NativeDescriptions.libera_material_parameter_constants(&pass, from, (uint)blocks.Length, &constants);
            if (result != 0) throw new InvalidOperationException("Invalid material parameters (" + result + ").");
            return constants;
        }

        private void Reserve(int instances)
        {
            if (buffer != null && buffer.count >= instances * count) return;
            buffer?.Release();
            buffer = new ComputeBuffer(Mathf.NextPowerOfTwo(Math.Max(16, instances)) * count, 16);
        }

        /// <summary>The kernel over particles output rows: parts instances each (part-major for CPU sprites); order names the drawn
        /// particles when it is not null. effectToWorld turns the world ports.</summary>
        internal unsafe void Write(ComputeBuffer outputs, int stride, ComputeBuffer order, int particles, int parts, bool partMajor,
            Matrix4x4 effectToWorld)
        {
            if (!shader)
            {
                var source = Resources.Load<ComputeShader>("LiberaGpuInstanceParameters");
                var world = offsetBlock >= 0 || directionBlock >= 0;
                var name = world ? "WriteWorld" : "Write";
                if (source == null || !source.HasKernel(name))
                    throw new InvalidOperationException("The shader LiberaGpuInstanceParameters is missing from Resources.");
                shader = LiberaComputeClone.Of(source);
                kernel = shader.FindKernel(name);
                written = false;
            }
            var constants = Constants(stride, order != null, particles, parts, partMajor, effectToWorld);
            // Only the world ports change after the first frame.
            if (!written || offsetBlock >= 0 || directionBlock >= 0)
            {
                for (var index = 0; index < MaxBlocks; ++index)
                {
                    offsetConstants[index] = constants.offsets[index];
                    valueConstants[index] = new Vector4(constants.values[index * 4], constants.values[index * 4 + 1],
                        constants.values[index * 4 + 2], constants.values[index * 4 + 3]);
                }
                shader.SetInts(OffsetsId, offsetConstants);
                shader.SetVectorArray(ValuesId, valueConstants);
                written = true;
            }
            Reserve(particles * parts);
            if (order == null) noOrder ??= new ComputeBuffer(1, 8);
            shader.SetBuffer(kernel, OutputsId, outputs);
            shader.SetBuffer(kernel, OrderId, order ?? noOrder);
            shader.SetBuffer(kernel, ChannelsId, buffer);
            shader.SetInt(CapacityId, (int)constants.capacity);
            shader.SetInt(OutputStrideId, (int)constants.outputStride);
            shader.SetInt(BlocksId, (int)constants.blocks);
            shader.SetInt(BaseId, (int)constants.first);
            LiberaFxReusedArrays.SetFour(shader, InfoId, (int)constants.info[0], (int)constants.info[1], (int)constants.info[2], (int)constants.info[3]);
            shader.Dispatch(kernel, (particles * parts + 63) / 64, 1, 1);
        }

        /// <summary>The CPU path: Begin, then one Set per instance, then Upload.</summary>
        internal void Begin(int instances, Matrix4x4 effectToWorld)
        {
            SetAxes(effectToWorld);
            Reserve(instances);
            if (rows.Length < instances * count) rows = new Vector4[buffer.count];
        }

        internal void Set(int instance, double[] outputs, int row)
        {
            for (var block = 0; block < count; ++block)
            {
                var value = values[block];
                var port = block == offsetBlock || block == directionBlock;
                if (block == AnimationBlock) // one number of the output row
                {
                    var place = (float)outputs[row + offsets[block]];
                    if (!float.IsNaN(place) && !float.IsInfinity(place)) value[AnimationLane] = place;
                }
                else if (offsets[block] >= 0)
                    for (var lane = 0; lane < (port ? 3 : 4); ++lane)
                    {
                        var read = (float)outputs[row + offsets[block] + lane];
                        if (!float.IsNaN(read) && !float.IsInfinity(read)) value[lane] = read;
                    }
                if (port)
                {
                    var units = block == offsetBlock ? axes[0].w : 1f;
                    var read = (Vector3)value;
                    for (var lane = 0; lane < 3; ++lane) value[lane] = Vector3.Dot(axes[lane], read) * units;
                }
                rows[instance * count + block] = value;
            }
        }

        /// <summary>After Set, how far the instance's material can move a vertex when it uses at most the whole World Offset.</summary>
        internal float Reach(int instance) => offsetBlock < 0 ? 0 : ((Vector3)rows[instance * count + offsetBlock]).magnitude;

        internal void Upload(int instances) => buffer.SetData(rows, 0, 0, instances * count);

        /// <summary>The draw's properties. expanded: every copy of the model carries its row in a UV channel; else row is the
        /// instance this draw shows (procedural instancing has its own index).</summary>
        internal Vector4 Layout(bool expanded, int row = 0) => new Vector4(firstChannel, count, expanded ? 1 : 0, row);

        internal void Bind(MaterialPropertyBlock block)
        {
            block.SetBuffer(LiberaFxMaterialParameters.BufferId, buffer);
            block.SetVector(LiberaFxMaterialParameters.LayoutId, Layout(false));
        }

        // Explicit diagnostics only: count float4 per instance.
        internal Vector4[] Read(int instances)
        {
            var result = new Vector4[instances * count];
            buffer.GetData(result, 0, 0, result.Length);
            return result;
        }

        internal int Blocks => count;

        public void Dispose()
        {
            buffer?.Release();
            noOrder?.Release();
            buffer = noOrder = null;
            if (!shader) return;
            if (Application.isPlaying) UnityEngine.Object.Destroy(shader);
            else UnityEngine.Object.DestroyImmediate(shader);
            shader = null;
        }
    }

#if UNITY_EDITOR
    // In the editor a package's parameter names are checked against the shader files the materials include, so a project that
    // did not write its files again after a change is told which name is missing. A build has only the package's channels,
    // which never change (append only).
    internal static class LiberaFxMaterialParameterFiles
    {
        private static readonly Dictionary<string, (string path, long written, Dictionary<string, int> channels)> lists =
            new Dictionary<string, (string, long, Dictionary<string, int>)>(StringComparer.Ordinal);

        internal static void Require(string fullName, int channel)
        {
            if (string.IsNullOrEmpty(fullName)) return; // a gap between two parameters
            var cut = fullName.IndexOf(".params/", StringComparison.Ordinal);
            if (cut <= 0) throw new InvalidOperationException("Material parameter '" + fullName + "' is not an '<owner>.params/<name>'.");
            var owner = fullName.Substring(0, cut);
            var name = fullName.Substring(cut + 8);
            var channels = Channels(owner, out var path);
            var remedy = " Write the project's shader files again: LiberaFxConverter parameters --project <project.lfxsettings> --plugin unity --outdir Assets/LiberaFxProject/Params.";
            if (channels == null)
                throw new InvalidOperationException("Material parameter '" + fullName + "': the project has no " + owner + ".hlsl with its parameters." + remedy);
            if (!channels.TryGetValue(name, out var found))
                throw new InvalidOperationException("Material parameter '" + fullName + "' is not in " + path + "." + remedy);
            if (found != channel)
                throw new InvalidOperationException("Material parameter '" + fullName + "' has channel " + channel + " in the effect and " + found +
                    " in " + path + "." + remedy);
        }

        private static readonly Dictionary<(Shader shader, string part), bool> included = new Dictionary<(Shader, string), bool>();
        internal const string ParameterReader = "LIBERA_PARAMETER_READER", ModelSpace = "LIBERA_MODEL_SPACE_INCLUDED";

        /// <summary>Whether the shader's source files include the file with this include guard (or use its sub graph).</summary>
        internal static bool IncludedBy(Shader shader, string part)
        {
            if (!shader) return false;
            if (included.TryGetValue((shader, part), out var known)) return known;
            var path = UnityEditor.AssetDatabase.GetAssetPath(shader);
            var result = false;
            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            // A Shader Graph's dependencies name its sub graphs' files; a text shader's do not name its includes.
            foreach (var file in string.IsNullOrEmpty(path) ? Array.Empty<string>() : UnityEditor.AssetDatabase.GetDependencies(path, true))
                if (file.EndsWith(".shader", StringComparison.OrdinalIgnoreCase) || file.EndsWith(".hlsl", StringComparison.OrdinalIgnoreCase))
                    result = result || Includes(file, part, seen);
            return included[(shader, part)] = result;
        }

        private static bool Includes(string file, string part, HashSet<string> seen)
        {
            var full = System.IO.Path.GetFullPath(file);
            if (file.StartsWith("Packages/com.unity.", StringComparison.Ordinal) || !seen.Add(full) || !System.IO.File.Exists(full)) return false;
            foreach (var line in System.IO.File.ReadAllLines(full))
            {
                if (line.IndexOf(part, StringComparison.Ordinal) >= 0) return true;
                var text = line.TrimStart();
                if (!text.StartsWith("#include", StringComparison.Ordinal)) continue;
                var parts = text.Split('"');
                if (parts.Length < 3) continue;
                if (Includes(parts[1], part, seen) || Includes(System.IO.Path.Combine(System.IO.Path.GetDirectoryName(full), parts[1]), part, seen)) return true;
            }
            return false;
        }

        private static Dictionary<string, int> Channels(string owner, out string path)
        {
            if (lists.TryGetValue(owner, out var known) && System.IO.File.Exists(known.path) &&
                System.IO.File.GetLastWriteTimeUtc(known.path).Ticks == known.written)
            {
                path = known.path;
                return known.channels;
            }
            lists.Remove(owner);
            var file = owner == "libera" ? "Parameters" : owner;
            foreach (var guid in UnityEditor.AssetDatabase.FindAssets(file))
            {
                path = UnityEditor.AssetDatabase.GUIDToAssetPath(guid);
                if (!string.Equals(System.IO.Path.GetFileName(path), file + ".hlsl", StringComparison.Ordinal)) continue;
                var full = System.IO.Path.GetFullPath(path);
                var written = System.IO.File.GetLastWriteTimeUtc(full).Ticks;
                var channels = new Dictionary<string, int>(StringComparer.Ordinal);
                var prefix = "#define LIBERA_CHANNEL_" + owner + "_";
                foreach (var line in System.IO.File.ReadAllLines(full))
                {
                    if (!line.StartsWith(prefix, StringComparison.Ordinal)) continue;
                    var parts = line.Substring(prefix.Length).Split(' ');
                    if (parts.Length == 2 && int.TryParse(parts[1], out var channel)) channels[parts[0]] = channel;
                }
                if (channels.Count == 0) continue;
                path = full;
                lists[owner] = (full, written, channels);
                return channels;
            }
            path = null;
            return null;
        }
    }
#endif
}
