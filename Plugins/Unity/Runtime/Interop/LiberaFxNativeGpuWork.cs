using UnityEngine;

namespace LiberaFx.Unity
{
    // liberafx/GpuWork.h: LIBERA_GPU_WORK_CONSTRAINT_*, LIBERA_GPU_WORK_STEP_*.
    internal enum NativeGpuWorkConstraintPass : uint { Begin = 0, Links = 1, Solve = 2 }
    internal enum NativeGpuWorkStepPart : uint { All = 0, Spawn = 1, Update = 2 }

    internal static unsafe class NativeGpuWork
    {
        internal const uint Unbound = 0xffffffff;
        internal const uint RowsOf = 0x80000000;

        /// <summary>All four rows of value.</summary>
        internal static void Matrix(float* rows, in Matrix4x4 value)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) rows[row * 4 + column] = value[row, column];
        }

        /// <summary>count: how many rows there are; the others are those of the identity.</summary>
        internal static Matrix4x4 Matrix(float* rows, int count)
        {
            var value = Matrix4x4.identity;
            for (var lane = 0; lane < count * 4; ++lane) value[lane / 4, lane % 4] = rows[lane];
            return value;
        }

        /// <summary>The first three rows of value, as the lists have them.</summary>
        internal static void Rows(float* rows, in Matrix4x4 value)
        {
            for (var row = 0; row < 3; ++row)
                for (var column = 0; column < 4; ++column) rows[row * 4 + column] = value[row, column];
        }

        internal static void Set(float* to, Vector3 value)
        {
            for (var axis = 0; axis < 3; ++axis) to[axis] = value[axis];
        }

        internal static void Set(float* to, Vector4 value)
        {
            for (var lane = 0; lane < 4; ++lane) to[lane] = value[lane];
        }
    }
}

// What Unity adds to the generated records.
namespace LiberaFx
{
    internal unsafe partial struct NativeGpuWorkInstances
    {
        /// <summary>first 0: effect to Unity's world. first 3: for a model the inverse of the basis, for a sprite the quad's axes.</summary>
        internal void SetRows(int first, in Matrix4x4 value)
        {
            for (var row = 0; row < 3; ++row)
                for (var column = 0; column < 4; ++column) rows[(first + row) * 4 + column] = value[row, column];
        }
    }

    internal unsafe partial struct NativeGpuWorkSort
    {
        /// <summary>Camera to effect space: columns Right, Up, Forward, Position.</summary>
        internal void SetView(in Matrix4x4 value)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column) view[row * 4 + column] = value[row, column];
        }

        /// <summary>The renderer's Fixed bounds, which Cells and Buckets need.</summary>
        internal void SetBox(double[] centre, double[] extent)
        {
            hasBox = 1;
            for (var axis = 0; axis < 3; ++axis)
            {
                boxCentre[axis] = centre[axis];
                boxExtent[axis] = extent[axis];
            }
        }
    }

    internal unsafe partial struct NativeGpuWorkGraph
    {
        /// <summary>viewRows: camera to effect space, columns Right, Up, Forward, Position. drawRows: simulation to effect space.</summary>
        internal void SetRows(in Matrix4x4 viewRows, in Matrix4x4 drawRows)
        {
            for (var row = 0; row < 4; ++row)
                for (var column = 0; column < 4; ++column)
                {
                    view[row * 4 + column] = viewRows[row, column];
                    draw[row * 4 + column] = drawRows[row, column];
                }
        }

        // #290, #562: what Finish State and the ages read.
        internal void SetScope(in Unity.LiberaScopeShaderValues scope)
        {
            finishTime = scope.finish.x;
            finishProgress = scope.finish.y;
            fixed (float* values = clock) scope.CopyClock(values);
        }

        internal void SetProjection(double[] value)
        {
            for (var lane = 0; lane < 4; ++lane) projection[lane] = (float)value[lane];
        }
    }
}
