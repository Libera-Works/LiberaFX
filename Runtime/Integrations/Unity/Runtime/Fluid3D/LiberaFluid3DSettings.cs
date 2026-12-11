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

        // Settings as Core read and checked them (libera_gpu_payload_fluid3d_settings).
        internal static unsafe LiberaFluid3DSettings FromCore(NativeGpuFluid3DSettings s)
        {
            var settings = new LiberaFluid3DSettings
            {
                model = (int)s.model, width = (int)s.width, height = (int)s.height, depth = (int)s.depth,
                pressureIterations = (int)s.pressureIterations, maximumSubsteps = (int)s.maximumSubsteps, marchSteps = (int)s.marchSteps,
                domainWidth = s.domainWidth, domainHeight = s.domainHeight, domainDepth = s.domainDepth, maximumStep = s.maximumStep,
                velocityDissipation = s.velocityDissipation, densityDissipation = s.densityDissipation, buoyancy = s.buoyancy,
                vorticity = s.vorticity, sourceEnabled = s.sourceEnabled != 0, sourceX = s.sourceX, sourceY = s.sourceY,
                sourceZ = s.sourceZ, sourceRadius = s.sourceRadius, sourceAmount = s.sourceAmount,
                sourceVelocityX = s.sourceVelocityX, sourceVelocityY = s.sourceVelocityY, sourceVelocityZ = s.sourceVelocityZ,
                fuelBurnRate = s.fuelBurnRate, ignitionTemperature = s.ignitionTemperature, heatYield = s.heatYield,
                coolingRate = s.coolingRate, sourceTemperature = s.sourceTemperature, gravity = s.gravity,
                initialWaterLevel = s.initialWaterLevel, maximumWaterSpeed = s.maximumWaterSpeed, colorR = s.colorR,
                colorG = s.colorG, colorB = s.colorB, colorA = s.colorA, absorption = s.absorption, emission = s.emission,
                foam = s.foam, publishThreshold = s.publishThreshold,
                forces = new LiberaFluid3DForceNode[s.forceCount],
                worldForces = new LiberaFluid2DWorldForce[s.worldForceCount]
            };
            var forces = s.forces;
            for (var index = 0; index < settings.forces.Length; ++index)
            {
                var w = forces + index * 12;
                settings.forces[index] = new LiberaFluid3DForceNode
                {
                    kind = (int)w[0], x = LiberaFluid2DSettings.F(w[1]), y = LiberaFluid2DSettings.F(w[2]),
                    z = LiberaFluid2DSettings.F(w[3]), strength = LiberaFluid2DSettings.F(w[4]),
                    frequency = LiberaFluid2DSettings.F(w[5]), seed = (int)w[6], octaves = (int)w[7], inputA = (int)w[8],
                    inputB = (int)w[9], roughness = LiberaFluid2DSettings.F(w[10]), animationSpeed = LiberaFluid2DSettings.F(w[11])
                };
            }
            var world = s.worldForces;
            for (var index = 0; index < settings.worldForces.Length; ++index)
                settings.worldForces[index] = new LiberaFluid2DWorldForce
                    { fieldIndex = (int)world[index * 3], output = (int)world[index * 3 + 1], strength = LiberaFluid2DSettings.F(world[index * 3 + 2]) };
            return settings;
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

    internal sealed class LiberaFxPreparedFluid3DProgram
    {
        internal string nodeId;
        internal LiberaFluid3DSettings settings;
        internal byte[][] drawMatrixRowNodeBytes;
        internal LiberaGpuFieldSourcePayload fieldSource;
        internal LiberaFluidFieldGrid fluidField;
    }
}
