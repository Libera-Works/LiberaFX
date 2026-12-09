using System;
using System.Collections.Generic;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Fluid 3D (docs/design/fluid-3d.md) as the shared runtime plan (Runtime/include/liberafx/gpu/LbFluid3D.h):
    // settings, the per-substep pass plan, stepping and the constant / node layouts of the SDK module Fluid3D.
    internal sealed class LiberaFluid3DForceNode
    {
        internal int kind; // Fluid 2D force kinds, evaluated with three components.
        internal float x, y, z, strength = 1, frequency = 1, roughness = .5f, animationSpeed;
        internal int seed, octaves = 3;
        internal int inputA, inputB; // 1-based earlier node, 0 = none.
    }

    internal sealed class LiberaFluid3DSettings
    {
        internal int model; // 0 Smoke, 1 Combustion, 2 Water.
        internal int width = 64, height = 64, depth = 64, pressureIterations = 30, maximumSubsteps = 4, marchSteps = 128;
        internal float domainWidth = 1, domainHeight = 1, domainDepth = 1, maximumStep = 1f / 60;
        internal float velocityDissipation = .1f, densityDissipation = .2f, buoyancy = 1, vorticity;
        internal bool sourceEnabled = true;
        internal float sourceX = .5f, sourceY = .12f, sourceZ = .5f, sourceRadius = .08f, sourceAmount = 10;
        internal float sourceVelocityX, sourceVelocityY = 2, sourceVelocityZ;
        internal float fuelBurnRate = 4, ignitionTemperature = .5f, heatYield = 2, coolingRate = 1, sourceTemperature = 1;
        internal float gravity = 9.81f, initialWaterLevel = .3f, maximumWaterSpeed = 4;
        internal float colorR = 1, colorG = 1, colorB = 1, colorA = 1;
        internal float absorption = 20, emission = 1, foam = 1, publishThreshold = .1f;
        internal LiberaFluid3DForceNode[] forces = Array.Empty<LiberaFluid3DForceNode>();
        internal LiberaFluid2DWorldForce[] worldForces = Array.Empty<LiberaFluid2DWorldForce>();

        internal long CellCount => (long)width * height * depth;

        internal void Validate()
        {
            static bool Range(float value, float min, float max) => !float.IsNaN(value) && !float.IsInfinity(value) && value >= min && value <= max;
            if (forces.Length > 8 || worldForces.Length > 4) throw new InvalidOperationException("Too many Fluid 3D force nodes.");
            for (var index = 0; index < forces.Length; index++)
            {
                var node = forces[index];
                if (node == null || node.kind < 0 || node.kind > 10 || node.inputA < 0 || node.inputA > index || node.inputB < 0 || node.inputB > index ||
                    !Range(node.x, -1000, 1000) || !Range(node.y, -1000, 1000) || !Range(node.z, -1000, 1000) ||
                    !Range(node.strength, 0, 100) || !Range(node.frequency, .001f, 1000) || node.seed < 0 || node.seed > 16777215 ||
                    node.octaves < 1 || node.octaves > 8 || !Range(node.roughness, 0, 1) || !Range(node.animationSpeed, -100, 100))
                    throw new InvalidOperationException("Invalid Fluid 3D cell-force node.");
            }
            foreach (var force in worldForces)
                if (force == null || force.fieldIndex < 0 || force.fieldIndex > 255 || force.output < 0 || force.output > 1 ||
                    !Range(force.strength, -1000, 1000))
                    throw new InvalidOperationException("Invalid Fluid 3D World force.");
            if (model < 0 || model > 2 || width < 8 || width > 256 || height < 8 || height > 256 || depth < 8 || depth > 256 ||
                CellCount > 1864135 || pressureIterations < 1 || pressureIterations > 128 || maximumSubsteps < 1 || maximumSubsteps > 64 ||
                marchSteps < 8 || marchSteps > 512 || !Range(maximumStep, .0001f, .05f) ||
                !Range(domainWidth, .001f, 10000) || !Range(domainHeight, .001f, 10000) || !Range(domainDepth, .001f, 10000) ||
                !Range(velocityDissipation, 0, 100) || !Range(densityDissipation, 0, 100) || !Range(buoyancy, -100, 100) ||
                !Range(vorticity, 0, 100) || !Range(sourceX, 0, 1) || !Range(sourceY, 0, 1) || !Range(sourceZ, 0, 1) ||
                !Range(sourceRadius, .0001f, 10000) || !Range(sourceAmount, 0, 1000) ||
                !Range(sourceVelocityX, -1000, 1000) || !Range(sourceVelocityY, -1000, 1000) || !Range(sourceVelocityZ, -1000, 1000) ||
                !Range(fuelBurnRate, 0, 100) || !Range(ignitionTemperature, .001f, 100) || !Range(heatYield, 0, 100) ||
                !Range(coolingRate, 0, 100) || !Range(sourceTemperature, 0, 100) || !Range(gravity, .001f, 100) ||
                !Range(initialWaterLevel, 0, 1) || !Range(maximumWaterSpeed, .001f, 1000) ||
                !Range(colorR, 0, 1) || !Range(colorG, 0, 1) || !Range(colorB, 0, 1) || !Range(colorA, 0, 1) ||
                !Range(absorption, 0, 10000) || !Range(emission, 0, 100) || !Range(foam, 0, 10) || !Range(publishThreshold, 0, 1000))
                throw new InvalidOperationException("Invalid or unsupported Fluid 3D settings.");
        }

        // Fluid3DField order; Published holds two float4 per cell.
        internal const int Velocity = 0, VelocityScratch = 1, State = 2, StateScratch = 3, Divergence = 4, Pressure = 5,
            PressureScratch = 6, Published = 7, FieldCount = 8;
        // Fluid3DPass order: ..., Output, Collect, FieldGrid (kernel names of the SDK module).
        internal const int Clear = 0, InitializeWater = 1, AdvectVelocity = 2, ApplyForces = 3, DivergencePass = 4, Jacobi = 5,
            ProjectVelocity = 6, AdvectState = 7, Publish = 8, Output = 9, Collect = 10, FieldGrid = 11;
        internal static readonly string[] Kernels =
            { "Clear", "InitializeWater", "AdvectVelocity", "ApplyForces", "Divergence", "Jacobi", "ProjectVelocity", "AdvectState", "Publish", "Output", "Collect", "FieldGrid" };

        /// <summary>The passes of one substep as (pass, read0, read1, write0, write1), -1 = none.</summary>
        internal int[][] Plan()
        {
            var passes = new List<int[]>
            {
                new[] { AdvectVelocity, Velocity, -1, VelocityScratch, -1 },
                new[] { ApplyForces, VelocityScratch, State, Velocity, -1 },
                new[] { DivergencePass, Velocity, State, Divergence, -1 }
            };
            var water = model == 2;
            if (!water) passes.Add(new[] { Clear, -1, -1, Pressure, -1 });
            var pressure = Pressure;
            var scratch = PressureScratch;
            // Water warm-starts from Pressure, so its count is rounded up to end there.
            var iterations = water ? (pressureIterations + 1) & ~1 : pressureIterations;
            for (var index = 0; index < iterations; index++)
            {
                passes.Add(new[] { Jacobi, pressure, Divergence, scratch, -1 });
                (pressure, scratch) = (scratch, pressure);
            }
            passes.Add(new[] { ProjectVelocity, Velocity, pressure, VelocityScratch, -1 });
            passes.Add(new[] { AdvectState, State, VelocityScratch, StateScratch, -1 });
            passes.Add(new[] { Publish, VelocityScratch, StateScratch, Velocity, State });
            passes.Add(new[] { Output, Velocity, State, Published, -1 });
            return passes.ToArray();
        }

        internal double MaximumStableStep()
        {
            if (model != 2) return maximumStep;
            return Math.Min(maximumStep, .4 / (maximumWaterSpeed * (width / (double)domainWidth + height / (double)domainHeight +
                depth / (double)domainDepth)));
        }

        /// <summary>Substeps and their length for one frame delta (none for zero).</summary>
        internal void Frame(double delta, out int substeps, out float stepDelta, out double discarded)
        {
            substeps = 0; stepDelta = 0; discarded = 0;
            if (double.IsNaN(delta) || double.IsInfinity(delta) || delta < 0) throw new ArgumentOutOfRangeException(nameof(delta));
            if (delta == 0) return;
            var step = MaximumStableStep();
            var duration = Math.Min(delta, step * maximumSubsteps);
            substeps = (int)Math.Min(maximumSubsteps, Math.Max(1, Math.Ceiling(duration / step)));
            stepDelta = (float)(duration / substeps);
            discarded = delta - duration;
        }

        /// <summary>The module constants (float4 each), as makeFluid3DConstants.</summary>
        internal void Constants(ComputeShader compute, float delta, double time)
        {
            compute.SetVector("_Grid", new Vector4(width, height, depth, delta));
            compute.SetVector("_Domain", new Vector4(domainWidth, domainHeight, domainDepth, vorticity));
            compute.SetVector("_Motion", new Vector4(velocityDissipation, densityDissipation, buoyancy, sourceEnabled ? 1 : 0));
            compute.SetVector("_Source", new Vector4(sourceX, sourceY, sourceZ, sourceRadius));
            compute.SetVector("_SourceVelocity", new Vector4(sourceVelocityX, sourceVelocityY, sourceVelocityZ, sourceAmount));
            compute.SetVector("_Model", new Vector4(model, gravity, initialWaterLevel, sourceTemperature));
            compute.SetVector("_Reaction", new Vector4(fuelBurnRate, ignitionTemperature, heatYield, coolingRate));
            compute.SetVector("_Color", new Vector4(colorR, colorG, colorB, colorA));
            compute.SetVector("_Time", new Vector4((float)(Math.Max(time, 0) % 4096), forces.Length, worldForces.Length, maximumWaterSpeed));
        }

        /// <summary>The Nodes buffer, as makeFluid3DNodes: four float4 per force node, then one per World force.</summary>
        internal Vector4[] Nodes()
        {
            var nodes = new Vector4[8 * 4 + 4];
            for (var index = 0; index < forces.Length; index++)
            {
                var node = forces[index];
                var output = node.kind < 3 || node.kind >= 7;
                foreach (var other in forces)
                    if (other.inputA == index + 1 || other.inputB == index + 1) output = false;
                nodes[index * 4] = new Vector4(node.kind, node.x, node.y, node.z);
                nodes[index * 4 + 1] = new Vector4(node.frequency, node.seed, node.octaves, node.roughness);
                nodes[index * 4 + 2] = new Vector4(node.animationSpeed, node.inputA, node.inputB, output ? 1 : 0);
                nodes[index * 4 + 3] = new Vector4(node.strength, 0, 0, 0);
            }
            for (var index = 0; index < worldForces.Length; index++)
                nodes[32 + index] = new Vector4(worldForces[index].fieldIndex, worldForces[index].output, worldForces[index].strength, 0);
            return nodes;
        }
    }

    internal sealed class LiberaFxFluid3DManifestProgram
    {
        internal string nodeId;
        internal LiberaFluid3DSettings settings;
        internal LiberaGpuFieldSourcePayload fieldSource; // null: not a World Field source
        internal LiberaFluidFieldGrid fluidField; // null: not a Fluid Field source
    }

    internal sealed class LiberaFxPreparedFluid3DProgram
    {
        internal string nodeId;
        internal LiberaFluid3DSettings settings;
        internal byte[][] drawMatrixRowNodeBytes;
        internal LiberaGpuFieldSourcePayload fieldSource;
        internal LiberaFluidFieldGrid fluidField;
    }
}
