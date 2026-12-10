using System;
using System.Collections.Generic;
using System.Text;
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
    /// Main thread only.
    /// </summary>
    public static class LiberaFxFluidPool
    {
        private static readonly LiberaFluidGridPool<LiberaFluidGrid> pool = new LiberaFluidGridPool<LiberaFluidGrid>();
        private static readonly Action<LiberaFluidGrid> destroy = Destroy;
        private static readonly Func<LiberaFluidGridKey, LiberaFluidGrid> allocate = Allocate;
        private static bool hooked, dropWarned;

        public static LiberaFxFluidPoolStatistics Statistics => pool.Statistics;

        /// <summary>
        /// Allocates idle grids for every Fluid 2D / Fluid 3D node of the package (root and templates), `copies` sets
        /// per node, and loads and validates the fluid compute shaders. Returns the grid sets now ready for the
        /// package (fewer than asked when the capacity or idle limit stops it).
        /// </summary>
        public static int Prewarm(LiberaFxSpawnableAsset package, int copies = 1)
        {
            if (package == null) throw new ArgumentNullException(nameof(package));
            if (package.PackageBytes == null || package.PackageBytes.Length == 0) throw new ArgumentException("The package has no bytes.", nameof(package));
            var keys = ReadKeys(package.PackageBytes);
            if (keys.Count == 0) return 0;
            Hook();
            RefreshCapacity();
            if (keys.Exists(key => key.kind == LiberaFluidGridKind.Fluid2D)) LiberaFluid2DInstance.ValidateAssets();
            if (keys.Exists(key => key.kind == LiberaFluidGridKind.Fluid3D)) LiberaFluid3DInstance.ValidateAssets();
            var counts = new Dictionary<LiberaFluidGridKey, int>();
            foreach (var key in keys) counts[key] = (counts.TryGetValue(key, out var count) ? count : 0) + Math.Max(0, copies);
            var ready = 0;
            foreach (var pair in counts) ready += pool.Prewarm(pair.Key, pair.Value, allocate);
            return ready;
        }

        /// <summary>Destroys every idle grid set (level unload, memory pressure). Live fluids keep theirs.</summary>
        public static void Trim() => pool.Trim(destroy);

        /// <summary>Overrides the idle limit in bytes (0 = unlimited); the default is 256 MiB.</summary>
        public static void SetIdleLimit(long bytes) => pool.SetIdleLimit(bytes, destroy);

        internal static LiberaFluidGrid Acquire(LiberaFluidGridKey key)
        {
            Hook();
            RefreshCapacity();
            switch (pool.Acquire(key, out var grid, allocate, destroy))
            {
                case LiberaFluidGridAcquire.Reused:
                    return PrepareReused(grid) ? grid : Replace(key, grid);
                case LiberaFluidGridAcquire.Allocated:
                    return grid;
                case LiberaFluidGridAcquire.Dropped:
                    var message = "LIBERA FX: a " + key + " fluid exceeds the fluid memory cap (" + pool.Capacity / (1024 * 1024) +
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
            pool.Release(key, grid, destroy);
        }

        private static LiberaFluidGrid Replace(LiberaFluidGridKey key, LiberaFluidGrid lost)
        {
            // A reused texture lost its contents (device reset): destroy the set and allocate a fresh one.
            Destroy(lost);
            pool.Forget(key);
            var grid = Allocate(key) ?? throw new InvalidOperationException("Could not allocate the " + key + " fluid grids.");
            pool.Release(key, grid, destroy);
            pool.Acquire(key, out grid, allocate, destroy);
            return grid;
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
            if (bytes != pool.Capacity) pool.SetCapacity(bytes, destroy);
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
                        grid.buffers[index] = new ComputeBuffer(index == LiberaFluid3DSettings.Published ? cells * 2 : cells, 16, ComputeBufferType.Structured);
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

        // The package's fluid grid keys: each fluidPrograms / fluid3DPrograms entry of the root and every template.
        private static List<LiberaFluidGridKey> ReadKeys(byte[] packageBytes)
        {
            var keys = new List<LiberaFluidGridKey>();
            using (var host = new NativeSpawnableHost(packageBytes))
            {
                if (host.GetRootPayload(SpawnableTemplatePayloadKind.GpuPrograms, out var root) == NativeResult.Ok) AddKeys(root, keys);
                if (host.GetTemplateCount(out var count) != NativeResult.Ok) return keys;
                for (ulong index = 0; index < count; ++index)
                    if (host.GetTemplateId(index, out var id) == NativeResult.Ok &&
                        host.GetTemplatePayload(id, SpawnableTemplatePayloadKind.GpuPrograms, out var payload) == NativeResult.Ok)
                        AddKeys(payload, keys);
            }
            return keys;
        }

        private static void AddKeys(byte[] payload, List<LiberaFluidGridKey> keys)
        {
            if (payload == null || payload.Length == 0) return;
            var manifest = JsonUtility.FromJson<GridManifest>(Encoding.UTF8.GetString(payload));
            if (manifest == null) return;
            foreach (var fluid in manifest.fluidPrograms ?? Array.Empty<GridProgram>())
                if (fluid?.settings != null && fluid.settings.width > 0 && fluid.settings.height > 0)
                    keys.Add(new LiberaFluidGridKey(LiberaFluidGridKind.Fluid2D, fluid.settings.width, fluid.settings.height));
            foreach (var volume in manifest.fluid3DPrograms ?? Array.Empty<GridProgram>())
                if (volume?.settings != null && volume.settings.width > 0 && volume.settings.height > 0 && volume.settings.depth > 0)
                    keys.Add(new LiberaFluidGridKey(LiberaFluidGridKind.Fluid3D, volume.settings.width, volume.settings.height, volume.settings.depth));
        }

        [Serializable] private sealed class GridManifest { public GridProgram[] fluidPrograms, fluid3DPrograms; }
        [Serializable] private sealed class GridProgram { public GridSettings settings; }
        [Serializable] private sealed class GridSettings { public int width, height, depth; }
    }
}
