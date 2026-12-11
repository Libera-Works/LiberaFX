using System;
using System.Runtime.InteropServices;

namespace LiberaFx.Unity
{
    // W3-2 / W4 (#82 W8-2): Ribbon Draw of a CPU particle system or of what a Field captured.
    // The topology rule turns the live particles into strips natively (libera_ribbon_topology_*),
    // as Unreal's and Godot's ribbon_adapter::Geometry do.
    [Serializable] internal sealed class LiberaFxRibbonTopologyPayload
    {
        public string rule;
        public int trailPoints, subdivisions;
        public double maxAge, maxSegment, maxParticles, tailWidth, tailAlpha, minDistance;
        public double[] center;
        // Neighbour rules and Filter (topology-ops-restore); 0 for the other rules.
        public double radius, maxDistance, blendWeight, filterLength;
        public int maxNeighbors, metric, falloff, aggregate, passes, includeSelf;
        // Custom Topology: the rule graph (base64 LFTP); empty for the built-in rules.
        public string program;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 8)]
    internal struct LiberaFxRibbonTopologyDesc
    {
        public uint rule, trailPoints;
        public double maxAge;
        public float maxSegment;
        public uint maxParticles;
        public float tailWidth, tailAlpha, minDistance;
        public uint subdivisions;
        public float centerX, centerY, centerZ;
        public float radius;
        public uint maxNeighbors;
        public float maxDistance;
        public uint metric, falloff, aggregate, passes;
        public float blendWeight;
        public uint includeSelf;
        public float filterLength;
    }

    internal static class LiberaFxRibbonTopologyNative
    {
#if UNITY_IOS && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "liberafx_native";
#endif
        internal const uint MaxParticles = 65536;
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_topology_create(ref LiberaFxRibbonTopologyDesc desc, out IntPtr topology);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern void libera_ribbon_topology_destroy(IntPtr topology);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_topology_set_program(IntPtr topology, [In] byte[] bytes, uint size);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_topology_update(IntPtr topology, double time,
            [In] NativeCpuParticleSnapshot[] particles, uint count);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_topology_generate(IntPtr topology, ref LiberaFxRibbonOptions options,
            uint ribbonMode, float widthScale, [In] float[] tint, [Out] SpriteVertex[] vertices, uint vertexCapacity,
            [Out] uint[] indices, uint indexCapacity, out LiberaFxRibbonCounts counts);
        // #127: the strips of the last update (borrowed native memory) and generation from replaced points / normals.
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_topology_strips(IntPtr topology, out IntPtr points, out uint pointCount,
            out IntPtr starts, out uint stripCount);
        [DllImport(Library, CallingConvention = CallingConvention.Cdecl)]
        internal static extern NativeResult libera_ribbon_topology_generate_points(IntPtr topology, [In] LiberaFxRibbonPoint[] points,
            uint pointCount, [In] float[] normals, ref LiberaFxRibbonOptions options, uint ribbonMode, float widthScale,
            [In] float[] tint, [Out] SpriteVertex[] vertices, uint vertexCapacity, [Out] uint[] indices, uint indexCapacity,
            out LiberaFxRibbonCounts counts);
    }

    /// <summary>Owner-thread-only native topology of one Ribbon Draw.</summary>
    internal sealed class LiberaFxRibbonTopology : IDisposable
    {
        private const int Page = 256;
        private readonly LiberaFxRibbonTopologyDesc desc;
        private readonly byte[] system;
        private readonly int field;
        private readonly float[] tint = new float[4];
        private NativeCpuParticleSnapshot[] particles = new NativeCpuParticleSnapshot[Page];
        private readonly NativeCpuParticleSnapshot[] page = new NativeCpuParticleSnapshot[Page];
        private IntPtr handle;

        internal LiberaFxRibbonTopology(LiberaFxRibbonTopologyDesc desc, byte[] program, byte[] system, int field)
        {
            this.desc = desc;
            this.system = system;
            this.field = field;
            var result = LiberaFxRibbonTopologyNative.libera_ribbon_topology_create(ref desc, out handle);
            if (result != NativeResult.Ok || handle == IntPtr.Zero)
            {
                throw new InvalidOperationException("Ribbon topology could not be created: " + result);
            }
            if (program != null && program.Length > 0)
            {
                result = LiberaFxRibbonTopologyNative.libera_ribbon_topology_set_program(handle, program, (uint)program.Length);
                if (result != NativeResult.Ok)
                {
                    LiberaFxRibbonTopologyNative.libera_ribbon_topology_destroy(handle);
                    handle = IntPtr.Zero;
                    throw new InvalidOperationException("Custom Topology program was rejected: " + result);
                }
            }
        }

        /// <summary>The Custom Topology rule graph bytes, or null for the built-in rules.</summary>
        internal static byte[] Program(LiberaFxRibbonTopologyPayload topology)
        {
            var custom = topology != null && topology.rule == "custom";
            if (!custom) return null;
            if (string.IsNullOrEmpty(topology.program))
            {
                throw new InvalidOperationException("Custom Topology has no program.");
            }
            return Convert.FromBase64String(topology.program);
        }

        /// <summary>Parses the payload's topology; field is the Field index for sourceKind "field", otherwise -1.</summary>
        internal static LiberaFxRibbonTopologyDesc Parse(LiberaFxRibbonTopologyPayload topology)
        {
            if (topology == null || Rule(topology.rule) < 0 ||
                topology.maxNeighbors < 0 || topology.metric < 0 || topology.falloff < 0 || topology.aggregate < 0 ||
                topology.passes < 0 || topology.includeSelf < 0 ||
                topology.trailPoints < 0 || topology.trailPoints > 4096 || topology.subdivisions < 0 || topology.subdivisions > 4096 ||
                topology.maxParticles < 1 || topology.maxParticles > LiberaFxRibbonTopologyNative.MaxParticles ||
                Math.Floor(topology.maxParticles) != topology.maxParticles ||
                (topology.center != null && topology.center.Length != 3))
            {
                throw new InvalidOperationException("Invalid Ribbon topology.");
            }
            var center = topology.center ?? new double[3];
            return new LiberaFxRibbonTopologyDesc
            {
                rule = (uint)Rule(topology.rule),
                trailPoints = (uint)topology.trailPoints, maxAge = Finite(topology.maxAge) == 0 ? 0 : topology.maxAge,
                maxSegment = Finite(topology.maxSegment), maxParticles = (uint)topology.maxParticles,
                tailWidth = Finite(topology.tailWidth), tailAlpha = Finite(topology.tailAlpha),
                minDistance = Finite(topology.minDistance), subdivisions = (uint)topology.subdivisions,
                centerX = Finite(center[0]), centerY = Finite(center[1]), centerZ = Finite(center[2]),
                // The native create validates which settings each rule may have.
                radius = Finite(topology.radius), maxNeighbors = (uint)topology.maxNeighbors,
                maxDistance = Finite(topology.maxDistance), metric = (uint)topology.metric, falloff = (uint)topology.falloff,
                aggregate = (uint)topology.aggregate, passes = (uint)topology.passes, blendWeight = Finite(topology.blendWeight),
                includeSelf = (uint)topology.includeSelf, filterLength = Finite(topology.filterLength)
            };
        }

        // The native LIBERA_RIBBON_TOPOLOGY_* ids; -1 for an unknown rule.
        private static int Rule(string rule) => rule switch
        {
            "chain" => 0, "trail" => 1, "radial" => 2, "spatial" => 3, "shortestPath" => 4, "propagation" => 5, "sequential" => 6, "custom" => 7,
            _ => -1
        };

        /// <summary>Reads the live particles (or the Field's capture) and generates every strip; grows the buffers.</summary>
        internal LiberaFxRibbonCounts Generate(NativeInstance.NativeSpawnableHostBase host, byte[] container, ulong instance,
            double time, LiberaFxRibbonOptions options, uint ribbonMode, float width, UnityEngine.Vector4 color,
            ref SpriteVertex[] vertices, ref uint[] indices, UnityEngine.Matrix4x4 placement,
            Func<LiberaFxRibbonPoint[], int, uint[], float[]> evaluate = null)
        {
            if (handle == IntPtr.Zero)
            {
                throw new ObjectDisposedException(nameof(LiberaFxRibbonTopology));
            }
            // Read one past the limit so too many particles is an error, not a silent cut.
            var limit = desc.maxParticles + 1u;
            var count = 0u;
            while (count < limit)
            {
                var want = (int)Math.Min(Page, limit - count);
                // CpuParticleRead takes its capacity from the array length.
                var buffer = field >= 0 || want == Page ? page : Slice(want);
                var result = field >= 0
                    ? host.CpuFieldRead(container, instance, (uint)field, count, buffer, 0, want, out var written)
                    : host.CpuParticleRead(container, instance, system, count, buffer, null, out written);
                if (result != NativeResult.Ok || written > want)
                {
                    throw new InvalidOperationException("Ribbon topology source read failed: " + result);
                }
                if (particles.Length < count + written)
                {
                    Array.Resize(ref particles, (int)Math.Max(particles.Length * 2, count + written));
                }
                Array.Copy(buffer, 0, particles, count, written);
                count += written;
                if (written < want)
                {
                    break;
                }
            }
            // #92: the rule runs in effect world (placement: Ribbon Draw Matrix x the producer's Draw Matrix).
            if (!placement.isIdentity)
            {
                for (var index = 0u; index < count; index++)
                {
                    var p = particles[index];
                    double x = p.PositionX, y = p.PositionY, z = p.PositionZ;
                    p.PositionX = placement.m00 * x + placement.m01 * y + placement.m02 * z + placement.m03;
                    p.PositionY = placement.m10 * x + placement.m11 * y + placement.m12 * z + placement.m13;
                    p.PositionZ = placement.m20 * x + placement.m21 * y + placement.m22 * z + placement.m23;
                    particles[index] = p;
                }
            }
            var update = LiberaFxRibbonTopologyNative.libera_ribbon_topology_update(handle, time, particles, count);
            if (update != NativeResult.Ok)
            {
                throw new InvalidOperationException("Ribbon topology update failed: " + update);
            }
            tint[0] = color.x;
            tint[1] = color.y;
            tint[2] = color.z;
            tint[3] = color.w;
            // #127: the Render Graph sees each strip point after Width and Tint (as list ribbons do), then replaces it.
            LiberaFxRibbonPoint[] points = null;
            float[] normals = null;
            var pointCount = 0u;
            if (evaluate != null)
            {
                var strips = LiberaFxRibbonTopologyNative.libera_ribbon_topology_strips(handle, out var native, out pointCount,
                    out var nativeStarts, out var stripCount);
                if (strips != NativeResult.Ok) throw new InvalidOperationException("Ribbon topology strips failed: " + strips);
                if (stripPoints.Length != pointCount) stripPoints = new LiberaFxRibbonPoint[pointCount];
                var stride = Marshal.SizeOf<LiberaFxRibbonPoint>();
                for (var index = 0; index < pointCount; index++)
                {
                    var p = Marshal.PtrToStructure<LiberaFxRibbonPoint>(native + index * stride);
                    p.width = Finite(p.width * (double)width);
                    p.r = Finite(p.r * (double)color.x); p.g = Finite(p.g * (double)color.y);
                    p.b = Finite(p.b * (double)color.z); p.a = Finite(p.a * (double)color.w);
                    stripPoints[index] = p;
                }
                // #128: the strips' first points, so each point's Tangent follows its own strip.
                var starts = new uint[stripCount];
                if (stripCount != 0)
                {
                    var copied = new int[stripCount];
                    Marshal.Copy(nativeStarts, copied, 0, (int)stripCount);
                    for (var strip = 0; strip < stripCount; strip++) starts[strip] = (uint)copied[strip];
                }
                normals = evaluate(stripPoints, (int)pointCount, starts);
                points = stripPoints;
                width = 1;
                tint[0] = tint[1] = tint[2] = tint[3] = 1;
            }
            var generated = LiberaFxRibbonTopologyNative.libera_ribbon_topology_generate_points(handle, points, pointCount, normals,
                ref options, ribbonMode, width, tint, vertices, (uint)vertices.Length, indices, (uint)indices.Length, out var counts);
            if (generated == NativeResult.InsufficientWork)
            {
                if (vertices.Length < counts.vertices) vertices = new SpriteVertex[Math.Max(counts.vertices, (uint)vertices.Length * 2)];
                if (indices.Length < counts.indices) indices = new uint[Math.Max(counts.indices, (uint)indices.Length * 2)];
                generated = LiberaFxRibbonTopologyNative.libera_ribbon_topology_generate_points(handle, points, pointCount, normals,
                    ref options, ribbonMode, width, tint, vertices, (uint)vertices.Length, indices, (uint)indices.Length, out counts);
            }
            if (generated != NativeResult.Ok)
            {
                throw new InvalidOperationException("Ribbon topology geometry failed: " + generated);
            }
            return counts;
        }

        private LiberaFxRibbonPoint[] stripPoints = Array.Empty<LiberaFxRibbonPoint>(); // #127
        private NativeCpuParticleSnapshot[] lastSlice = Array.Empty<NativeCpuParticleSnapshot>();
        private NativeCpuParticleSnapshot[] Slice(int length)
        {
            if (lastSlice.Length != length) lastSlice = new NativeCpuParticleSnapshot[length];
            return lastSlice;
        }

        private static float Finite(double value)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) || Math.Abs(value) > float.MaxValue)
            {
                throw new InvalidOperationException("Ribbon topology contains a non-finite value.");
            }
            return (float)value;
        }

        public void Dispose()
        {
            if (handle != IntPtr.Zero)
            {
                LiberaFxRibbonTopologyNative.libera_ribbon_topology_destroy(handle);
                handle = IntPtr.Zero;
            }
        }
    }
}
