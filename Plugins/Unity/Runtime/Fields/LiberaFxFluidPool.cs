using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>A pooled fluid grid set: Fluid 2D seven grids and three output textures, Fluid 3D eight grids.</summary>
    internal sealed class LiberaFluidGrid
    {
        internal ComputeBuffer[] buffers;
        internal RenderTexture output, fieldOutput, colorOutput; // Fluid 2D only.
    }

    /// <summary>Thrown when the fluid memory cap refuses a grid: the scope skips that fluid.</summary>
    internal sealed class LiberaFluidGridDroppedException : Exception
    {
        internal LiberaFluidGridDroppedException(string message) : base(message) { }
    }

    /// <summary>
    /// #123 fluid grid preallocation and pooling (docs/design/fluid-prealloc.md). Fluid 2D / 3D grids come from one
    /// process-wide pool: a stopped fluid returns its grids, the next play of the same size reuses them, and
    /// <see cref="Prewarm"/> allocates them at load time so the first play does not allocate. The capacity is the
    /// runtime profile's fluidMemoryMiB (none = unlimited); idle grids are kept within 256 MiB until <see cref="Trim"/>.
    /// Core's grid pool (Fields.h) applies those rules; Unity allocates the grid sets. Main thread only.
    /// </summary>
    public static class LiberaFxFluidPool
    {
        private static LiberaFluidGridPool pool;
        private static bool hooked, dropWarned;

        private static LiberaFluidGridPool Pool => pool ??= new LiberaFluidGridPool(Allocate, Destroy);

        public static LiberaFxFluidPoolStatistics Statistics => Pool.Statistics;

        /// <summary>
        /// Allocates idle grids for every Fluid 2D / Fluid 3D node of the package (root and templates), `copies` sets
        /// per node, and loads and validates the fluid compute shaders. Returns the grid sets now ready for the
        /// package (fewer than asked when the capacity or idle limit stops it).
        /// </summary>
        public static int Prewarm(LiberaFxEffectAsset package, int copies = 1)
        {
            if (package == null) throw new ArgumentNullException(nameof(package));
            if (package.PackageBytes == null || package.PackageBytes.Length == 0) throw new ArgumentException("The package has no bytes.", nameof(package));
            var keys = ReadKeys(LiberaFxAssetOverride.PlayedPackage(package.PackageBytes)); // #141: what the next effect plays
            if (keys.Count == 0) return 0;
            Hook();
            RefreshCapacity();
            if (keys.Exists(key => key.kind == LiberaFluidGridKind.Fluid2D)) LiberaFluid2DInstance.ValidateAssets();
            if (keys.Exists(key => key.kind == LiberaFluidGridKind.Fluid3D)) LiberaFluid3DInstance.ValidateAssets();
            var counts = new Dictionary<LiberaFluidGridKey, int>();
            foreach (var key in keys) counts[key] = (counts.TryGetValue(key, out var count) ? count : 0) + Math.Max(0, copies);
            var ready = 0;
            foreach (var pair in counts) ready += Pool.Prewarm(pair.Key, pair.Value);
            return ready;
        }

        /// <summary>Destroys every idle grid set (level unload, memory pressure). Live fluids keep theirs.</summary>
        public static void Trim() => Pool.Trim();

        /// <summary>Overrides the idle limit in bytes (0 = unlimited); the default is 256 MiB.</summary>
        public static void SetIdleLimit(long bytes) => Pool.SetIdleLimit(bytes);

        internal static LiberaFluidGrid Acquire(LiberaFluidGridKey key)
        {
            Hook();
            RefreshCapacity();
            switch (Pool.Acquire(key, out var grid))
            {
                case LiberaFluidGridAcquire.Reused:
                    return PrepareReused(grid) ? grid : Replace(key, grid);
                case LiberaFluidGridAcquire.Allocated:
                    return grid;
                case LiberaFluidGridAcquire.Dropped:
                    var message = "LIBERA FX: a " + key + " fluid exceeds the fluid memory cap (" + Pool.Capacity / (1024 * 1024) +
                        " MiB, profile fluidMemoryMiB); it does not run.";
                    if (!dropWarned) Debug.LogWarning(message);
                    dropWarned = true;
                    throw new LiberaFluidGridDroppedException(message);
                default:
                    throw new InvalidOperationException("Could not allocate the " + key + " fluid grids.");
            }
        }

        internal static void Release(LiberaFluidGridKey key, LiberaFluidGrid grid)
        {
            if (grid == null) return;
            Pool.Release(key, grid);
            if (LiberaGpuRetirement.Ended) Trim(); // #549: nobody plays another fluid
        }

        private static LiberaFluidGrid Replace(LiberaFluidGridKey key, LiberaFluidGrid lost)
        {
            // A reused texture lost its contents (device reset): destroy the set, tell the pool, and acquire again.
            Destroy(lost);
            Pool.Forget(key, lost);
            return Acquire(key);
        }

        private static bool PrepareReused(LiberaFluidGrid grid)
        {
            foreach (var buffer in grid.buffers) if (buffer == null || !buffer.IsValid()) return false;
            foreach (var texture in new[] { grid.output, grid.fieldOutput, grid.colorOutput })
                if (texture != null && !texture.IsCreated() && !texture.Create()) return false;
            return true;
        }

        private static void RefreshCapacity()
        {
            var tier = LiberaFxRuntimeProfile.Tier(default);
            var mib = LiberaFxRuntimeProfile.Limit(LiberaFxRuntimeProfile.FluidMemoryMiB, tier, 0);
            var bytes = mib >= long.MaxValue / (1024 * 1024) ? 0 : (long)mib * 1024 * 1024;
            if (bytes != Pool.Capacity) Pool.SetCapacity(bytes);
        }

        private static void Hook()
        {
            if (hooked) return;
            hooked = true;
            Application.quitting += Trim;
#if UNITY_EDITOR
            UnityEditor.AssemblyReloadEvents.beforeAssemblyReload += Trim;
#endif
        }

        private static LiberaFluidGrid Allocate(LiberaFluidGridKey key)
        {
            var grid = new LiberaFluidGrid();
            try
            {
                var cells = checked((int)key.Cells);
                if (key.kind == LiberaFluidGridKind.Fluid3D)
                {
                    grid.buffers = new ComputeBuffer[LiberaFluid3DSettings.FieldCount];
                    for (var index = 0; index < grid.buffers.Length; index++)
                        grid.buffers[index] = new ComputeBuffer(index == NativeFluid.FieldPublished ? cells * 2 : cells, 16, ComputeBufferType.Structured);
                    return grid;
                }
                grid.buffers = new ComputeBuffer[7];
                for (var index = 0; index < grid.buffers.Length; index++)
                    grid.buffers[index] = new ComputeBuffer(cells, 16, ComputeBufferType.Structured);
                var descriptor = new RenderTextureDescriptor(key.width, key.height)
                {
                    graphicsFormat = GraphicsFormat.R16G16B16A16_SFloat,
                    depthBufferBits = 0, enableRandomWrite = true, msaaSamples = 1
                };
                grid.output = Texture(descriptor, "Libera FX Fluid2D " + key);
                descriptor.graphicsFormat = GraphicsFormat.R32G32B32A32_SFloat;
                grid.fieldOutput = Texture(descriptor, "Libera FX Fluid2D Fields " + key);
                descriptor.graphicsFormat = GraphicsFormat.R16G16B16A16_SFloat;
                grid.colorOutput = Texture(descriptor, "Libera FX Fluid2D Color " + key);
                return grid;
            }
            catch
            {
                Destroy(grid);
                throw;
            }
        }

        private static RenderTexture Texture(RenderTextureDescriptor descriptor, string name)
        {
            var texture = new RenderTexture(descriptor)
            {
                name = name, hideFlags = HideFlags.DontSave, filterMode = FilterMode.Bilinear, wrapMode = TextureWrapMode.Clamp
            };
            if (!texture.Create())
            {
                DestroyObject(texture);
                throw new InvalidOperationException("Could not allocate a Fluid2D output texture.");
            }
            return texture;
        }

        private static void Destroy(LiberaFluidGrid grid)
        {
            if (grid == null) return;
            if (grid.buffers != null) foreach (var buffer in grid.buffers) buffer?.Release();
            foreach (var texture in new[] { grid.output, grid.fieldOutput, grid.colorOutput })
                if (texture) { texture.Release(); DestroyObject(texture); }
            grid.buffers = null;
            grid.output = grid.fieldOutput = grid.colorOutput = null;
        }

        private static void DestroyObject(UnityEngine.Object value)
        {
            if (Application.isPlaying) UnityEngine.Object.Destroy(value);
            else UnityEngine.Object.DestroyImmediate(value);
        }

        // The package's fluid grid keys: each Fluid 2D / Fluid 3D of the root and every template, as Core reads the
        // scope's GPU payload (libera_gpu_payload_read).
        private static List<LiberaFluidGridKey> ReadKeys(byte[] packageBytes)
        {
            var keys = new List<LiberaFluidGridKey>();
            using (var host = new NativeSpawnableHost(packageBytes))
            {
                AddKeys(Payload(host, null, SpawnableTemplatePayloadKind.GpuContainers), Payload(host, null, SpawnableTemplatePayloadKind.GpuPrograms),
                    Payload(host, null, SpawnableTemplatePayloadKind.RenderConfiguration), keys);
                if (host.GetTemplateCount(out var count) != NativeResult.Ok) return keys;
                for (ulong index = 0; index < count; ++index)
                    if (host.GetTemplateId(index, out var id) == NativeResult.Ok)
                        AddKeys(Payload(host, id, SpawnableTemplatePayloadKind.GpuContainers), Payload(host, id, SpawnableTemplatePayloadKind.GpuPrograms),
                            Payload(host, id, SpawnableTemplatePayloadKind.RenderConfiguration), keys);
            }
            return keys;
        }

        private static byte[] Payload(NativeSpawnableHost host, byte[] template, SpawnableTemplatePayloadKind kind)
        {
            var result = template == null ? host.GetRootPayload(kind, out var bytes) : host.GetTemplatePayload(template, kind, out bytes);
            return result == NativeResult.Ok ? bytes : null;
        }

        private static void AddKeys(byte[] containers, byte[] programs, byte[] render, List<LiberaFluidGridKey> keys)
        {
            if (programs == null || programs.Length == 0) return;
            using (var payload = NativeGpuPayload.Read(containers, programs, render))
            {
                for (var index = 0u; index < payload.Info.fluid2DCount; ++index)
                {
                    var settings = payload.Fluid2DSettings(index);
                    keys.Add(new LiberaFluidGridKey(LiberaFluidGridKind.Fluid2D, (int)settings.width, (int)settings.height));
                }
                for (var index = 0u; index < payload.Info.fluid3DCount; ++index)
                {
                    var settings = payload.Fluid3DSettings(index);
                    keys.Add(new LiberaFluidGridKey(LiberaFluidGridKind.Fluid3D, (int)settings.width, (int)settings.height, (int)settings.depth));
                }
            }
        }
    }
}
