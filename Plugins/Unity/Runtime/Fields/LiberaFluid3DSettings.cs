using System;

namespace LiberaFx.Unity
{
    // Fluid 3D (docs/design/fluid-3d.md) settings as Core read them. Core validates them, plans the passes of a substep,
    // steps a frame and writes the constants and nodes of the SDK module Fluid3D (Fields.h).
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
        internal float sourceSeconds; // 0: the source never stops
        internal float sourceVelocityX, sourceVelocityY = 2, sourceVelocityZ;
        internal float fuelBurnRate = 4, ignitionTemperature = .5f, heatYield = 2, coolingRate = 1, sourceTemperature = 1;
        internal float gravity = 9.81f, initialWaterLevel = .3f, maximumWaterSpeed = 4;
        internal float colorR = 1, colorG = 1, colorB = 1, colorA = 1;
        internal float absorption = 20, emission = 1, foam = 1, publishThreshold = .1f;
        // How much of the camera's exposure is taken out again (docs/design/fluid-3d.md §5.3). URP has no automatic exposure
        // and this is drawn unlit: read, but nothing to take out.
        internal float exposureCompensation;
        internal NativeFluid3DLight light = new NativeFluid3DLight { directionY = 1 }; // docs/design/fluid-3d-light.md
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
                foam = s.foam, publishThreshold = s.publishThreshold, exposureCompensation = s.exposureCompensation,
                light = s.light, sourceSeconds = s.sourceSeconds,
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

        // The grids (LIBERA_FLUID_FIELD_*; Published, two float4 a cell, is NativeFluid.FieldPublished) and the Fluid3D
        // module's kernels in LIBERA_FLUID3D_PASS_* order (10 is Collect, dispatched by the engine).
        internal const int FieldCount = 8;
        internal static readonly string[] Kernels =
            { "Clear", "InitializeWater", "AdvectVelocity", "ApplyForces", "Divergence", "Jacobi", "ProjectVelocity", "AdvectState", "Publish", "Output", "Collect", "FieldGrid" };

        /// <summary>The settings as Core reads them (Fields.h LiberaFluid3DSettings).</summary>
        internal unsafe NativeFluid3DSettings Native()
        {
            var forceNodes = forces ?? Array.Empty<LiberaFluid3DForceNode>();
            var world = worldForces ?? Array.Empty<LiberaFluid2DWorldForce>();
            if (forceNodes.Length > 8 || world.Length > 4)
                throw new InvalidOperationException("Fluid 3D has more than 8 force nodes or 4 World forces.");
            var s = new NativeFluid3DSettings
            {
                structSize = (uint)sizeof(NativeFluid3DSettings), version = 1, model = (uint)model, width = (uint)width,
                height = (uint)height, depth = (uint)depth, domainWidth = domainWidth, domainHeight = domainHeight,
                domainDepth = domainDepth, pressureIterations = (uint)pressureIterations, maximumStep = maximumStep,
                maximumSubsteps = (uint)maximumSubsteps, velocityDissipation = velocityDissipation,
                densityDissipation = densityDissipation, buoyancy = buoyancy, vorticity = vorticity,
                sourceEnabled = sourceEnabled ? (byte)1 : (byte)0, sourceX = sourceX, sourceY = sourceY, sourceZ = sourceZ,
                sourceRadius = sourceRadius, sourceAmount = sourceAmount, sourceVelocityX = sourceVelocityX,
                sourceVelocityY = sourceVelocityY, sourceVelocityZ = sourceVelocityZ, fuelBurnRate = fuelBurnRate,
                ignitionTemperature = ignitionTemperature, heatYield = heatYield, coolingRate = coolingRate,
                sourceTemperature = sourceTemperature, gravity = gravity, initialWaterLevel = initialWaterLevel,
                maximumWaterSpeed = maximumWaterSpeed, colorR = colorR, colorG = colorG, colorB = colorB, colorA = colorA,
                absorption = absorption, marchSteps = (uint)marchSteps, emission = emission, foam = foam,
                publishThreshold = publishThreshold, exposureCompensation = exposureCompensation, light = light, sourceSeconds = sourceSeconds, forceCount = (uint)forceNodes.Length, worldForceCount = (uint)world.Length
            };
            for (var index = 0; index < forceNodes.Length; ++index)
            {
                var node = forceNodes[index];
                var w = s.forces + index * 12;
                w[0] = (uint)node.kind; w[1] = LiberaFluid2DSettings.U(node.x); w[2] = LiberaFluid2DSettings.U(node.y);
                w[3] = LiberaFluid2DSettings.U(node.z); w[4] = LiberaFluid2DSettings.U(node.strength);
                w[5] = LiberaFluid2DSettings.U(node.frequency); w[6] = (uint)node.seed; w[7] = (uint)node.octaves;
                w[8] = (uint)node.inputA; w[9] = (uint)node.inputB; w[10] = LiberaFluid2DSettings.U(node.roughness);
                w[11] = LiberaFluid2DSettings.U(node.animationSpeed);
            }
            LiberaFluid2DSettings.WorldForces(world, s.worldForces);
            return s;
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
