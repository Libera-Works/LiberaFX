using System;

namespace LiberaFx.Unity
{
    // A cell-force graph node (liberafx/gpu/LbFluid2D.h Fluid2DForceNode); inputs are 1-based earlier nodes, 0 = none.
    internal sealed class LiberaFluid2DForceNode
    {
        internal int kind;
        internal float x, y, strength = 1, frequency = 1, roughness = .5f, animationSpeed;
        internal int seed, octaves = 3;
        internal int inputA, inputB;
    }
    // A World Field that pushes the fluid (world-layers.md §4.6); the name was lowered to a Field table index.
    internal sealed class LiberaFluid2DWorldForce
    {
        internal int fieldIndex;
        internal int output; // 0 Force, 1 Direction x Influence.
        internal float strength = 1;
    }
    /// <summary>Statistics for the most recent simulation call.</summary>
    public struct LiberaFluid2DFrameStats
    {
        public int Substeps { get; internal set; }
        public double DiscardedDelta { get; internal set; }
    }

    // Fluid 2D settings (liberafx/gpu/LbFluid2D.h Fluid2DSettings) as Core read and checked them
    // (libera_gpu_payload_fluid2d_settings).
    internal sealed class LiberaFluid2DSettings
    {
        public int version = 1, width, height, pressureIterations, maximumSubsteps;
        public float domainWidth, domainHeight, maximumStep, velocityDissipation, densityDissipation;
        public bool sourceEnabled;
        public float sourceX, sourceY, sourceRadius, sourceDensity, sourceVelocityX, sourceVelocityY, buoyancy;
        public float colorR, colorG, colorB, colorA;
        public float vorticity;
        public float gravity = 9.81f, initialWaterDepth = .25f, maximumWaterSpeed = 4, fuelBurnRate = 4;
        public float ignitionTemperature = .5f, heatYield = 2, coolingRate = 1, sourceTemperature = 1;
        // 0 Smoke, 1 FreeSurface, 2 ShallowWater, 3 Combustion.
        internal int ModelId;
        internal LiberaFluid2DForceNode[] forces = Array.Empty<LiberaFluid2DForceNode>();
        internal LiberaFluid2DWorldForce[] worldForces = Array.Empty<LiberaFluid2DWorldForce>();

        internal double MaximumStableStep()
        {
            if (ModelId != 1 && ModelId != 2) return maximumStep;
            var speed = (double)maximumWaterSpeed;
            if (ModelId == 2) speed += Math.Sqrt((double)gravity * initialWaterDepth * 16);
            return Math.Min(maximumStep, .4 / (speed * (width / (double)domainWidth + height / (double)domainHeight)));
        }

        internal static unsafe LiberaFluid2DSettings FromCore(NativeGpuFluid2DSettings s)
        {
            var settings = new LiberaFluid2DSettings
            {
                version = (int)s.version, width = (int)s.width, height = (int)s.height,
                pressureIterations = (int)s.pressureIterations, maximumSubsteps = (int)s.maximumSubsteps,
                domainWidth = s.domainWidth, domainHeight = s.domainHeight, maximumStep = s.maximumStep,
                velocityDissipation = s.velocityDissipation, densityDissipation = s.densityDissipation,
                sourceEnabled = s.sourceEnabled != 0, sourceX = s.sourceX, sourceY = s.sourceY, sourceRadius = s.sourceRadius,
                sourceDensity = s.sourceDensity, sourceVelocityX = s.sourceVelocityX, sourceVelocityY = s.sourceVelocityY,
                buoyancy = s.buoyancy, vorticity = s.vorticity, gravity = s.gravity, initialWaterDepth = s.initialWaterDepth,
                maximumWaterSpeed = s.maximumWaterSpeed, fuelBurnRate = s.fuelBurnRate,
                ignitionTemperature = s.ignitionTemperature, heatYield = s.heatYield, coolingRate = s.coolingRate,
                sourceTemperature = s.sourceTemperature, colorR = s.colorR, colorG = s.colorG, colorB = s.colorB,
                colorA = s.colorA, ModelId = (int)s.model,
                forces = new LiberaFluid2DForceNode[s.forceCount],
                worldForces = new LiberaFluid2DWorldForce[s.worldForceCount]
            };
            var forces = s.forces;
            for (var index = 0; index < settings.forces.Length; ++index)
            {
                var w = forces + index * 12;
                settings.forces[index] = new LiberaFluid2DForceNode
                {
                    kind = (int)w[0], x = F(w[1]), y = F(w[2]), strength = F(w[4]), frequency = F(w[5]),
                    seed = (int)w[6], octaves = (int)w[7], inputA = (int)w[8], inputB = (int)w[9],
                    roughness = F(w[10]), animationSpeed = F(w[11])
                };
            }
            var world = s.worldForces;
            for (var index = 0; index < settings.worldForces.Length; ++index)
                settings.worldForces[index] = new LiberaFluid2DWorldForce
                    { fieldIndex = (int)world[index * 3], output = (int)world[index * 3 + 1], strength = F(world[index * 3 + 2]) };
            return settings;
        }

        internal static float F(uint word) => BitConverter.Int32BitsToSingle((int)word);
    }
}
